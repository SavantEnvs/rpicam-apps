#!/usr/bin/env bash
# mayhem/build.sh — build rpicam-apps' library (librpicam_app) twice and the fuzz harnesses.
#
#   build/fuzz  librpicam_app.a with $SANITIZER_FLAGS -fsanitize=fuzzer-no-link $DEBUG_FLAGS (the fuzzed
#               code gets sanitizers AND SanitizerCoverage, so libFuzzer/Mayhem see its edges)
#   build/test  librpicam_app.a with the project's normal flags, for mayhem/test.sh's oracle
#   build/bin   one libFuzzer binary + one -standalone reproducer per harness, and the oracle
#
# libcamera comes from the image (/usr/local, built from pinned source by mayhem/Dockerfile); every
# other dependency is an apt -dev package, so this re-runs offline. `build/` is gitignored upstream.
set -euo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH

: "${SANITIZER_FLAGS=-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer}"
: "${DEBUG_FLAGS:=-g -gdwarf-3}"
: "${CC:=clang}" ; : "${CXX:=clang++}" ; : "${LIB_FUZZING_ENGINE:=-fsanitize=fuzzer}"
: "${MAYHEM_JOBS:=$(nproc)}"
: "${COVERAGE_FLAGS=}"
: "${SRC:=/mayhem}"
export CC CXX

cd "$SRC"

# Only what librpicam_app needs; every optional backend (preview windows, libav, Hailo, ...) is off.
MESON_OPTS=(-Ddefault_library=static -Dwerror=false -Dbuildtype=plain
	-Denable_libav=disabled -Denable_drm=disabled -Denable_egl=disabled -Denable_qt=disabled
	-Denable_wayland=disabled -Denable_hailo=disabled -Denable_opencv=disabled -Denable_tflite=disabled)

meson_build() { # dir, cpp flags, link flags
	local dir="$1" flags="$2" ldflags="$3" mode=()
	[ -f "$dir/build.ninja" ] && mode=(--reconfigure)
	meson setup "${mode[@]}" "$dir" "${MESON_OPTS[@]}" -Dc_args="$flags" -Dcpp_args="$flags" \
		-Dc_link_args="$ldflags" -Dcpp_link_args="$ldflags"
	ninja -C "$dir" -j"$MAYHEM_JOBS" librpicam_app.a
}

# -fsanitize=fuzzer-no-link unconditionally (also with SANITIZER_FLAGS empty): $LIB_FUZZING_ENGINE only
# instruments the harness TU, so without it the library's parsers/writers would give no coverage.
FUZZ_COV="-fsanitize=fuzzer-no-link"
meson_build build/fuzz "-O1 $SANITIZER_FLAGS $FUZZ_COV $DEBUG_FLAGS" "$SANITIZER_FLAGS $FUZZ_COV"
meson_build build/test "-O2 $COVERAGE_FLAGS" "$COVERAGE_FLAGS"

mkdir -p build/bin
DEPS_LIBS="$(pkg-config --libs libcamera libexif libjpeg libtiff-4 libpng) -lboost_program_options -ldl -lpthread"
INCS="-I$SRC -I$SRC/build/fuzz $(pkg-config --cflags libcamera)"
CXXSTD="-std=c++20"

$CC $SANITIZER_FLAGS $DEBUG_FLAGS -c mayhem/lsan_off.cc -o build/bin/lsan_off.o
$CC $SANITIZER_FLAGS $DEBUG_FLAGS -c "$STANDALONE_FUZZ_MAIN" -o build/bin/standalone_main.o

# The post-processing stages core-postproc.so would provide (post_processing_stages/meson.build:
# core_postproc_src); linked straight into the JSON harness so they self-register.
POSTPROC_SRC="post_processing_stages/hdr_stage.cpp post_processing_stages/motion_detect_stage.cpp
	post_processing_stages/negate_stage.cpp post_processing_stages/acoustic_focus_stage.cpp"

for h in jpeg_save_fuzzer dng_save_fuzzer image_writers_fuzzer options_config_fuzzer postproc_json_fuzzer; do
	extra=""
	[ "$h" = postproc_json_fuzzer ] && extra="$POSTPROC_SRC"
	for kind in fuzz standalone; do
		if [ "$kind" = fuzz ]; then out="build/bin/$h"; drv="$LIB_FUZZING_ENGINE"; else out="build/bin/$h-standalone"; drv="build/bin/standalone_main.o"; fi
		# shellcheck disable=SC2086
		$CXX $CXXSTD -O1 $SANITIZER_FLAGS $FUZZ_COV $DEBUG_FLAGS $INCS "mayhem/harnesses/$h.cpp" $extra $drv \
			build/bin/lsan_off.o build/fuzz/librpicam_app.a $DEPS_LIBS -o "$out"
	done
done

# The functional oracle (normal flags, against build/test).
# shellcheck disable=SC2086
$CXX $CXXSTD -O2 $COVERAGE_FLAGS -I"$SRC" -I"$SRC/build/test" $(pkg-config --cflags libcamera) \
	mayhem/tests/oracle.cpp build/test/librpicam_app.a $DEPS_LIBS -o build/bin/oracle
