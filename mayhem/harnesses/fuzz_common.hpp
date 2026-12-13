// Shared helpers for the rpicam-apps fuzz harnesses.
//
// Every harness drives rpicam-apps through its public library API (librpicam_app): command-line
// options go through StillOptions::Parse exactly as rpicam-still parses argv, and frames go to the
// exported image writers (jpeg_save, dng_save, png_save, bmp_save, yuv_save).
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include <unistd.h>

#include <libcamera/control_ids.h>
#include <libcamera/controls.h>

#include "core/rpicam_app.hpp"
#include "core/still_options.hpp"
#include "output/output.hpp"

namespace fuzz
{

// Consumes an input front to back.
class Reader
{
public:
	Reader(const uint8_t *data, size_t size) : p_(data), end_(data + size) {}
	size_t left() const { return end_ - p_; }
	uint8_t u8() { return p_ < end_ ? *p_++ : 0; }
	uint16_t u16() { return u8() | (uint16_t(u8()) << 8); }
	uint32_t u32() { return u16() | (uint32_t(u16()) << 16); }
	float f32()
	{
		uint32_t v = u32();
		float f;
		memcpy(&f, &v, sizeof(f));
		return f;
	}
	// Text up to (not including) the next NUL, or to the end of the input.
	std::string text()
	{
		const uint8_t *s = p_;
		while (p_ < end_ && *p_)
			p_++;
		std::string t(reinterpret_cast<const char *>(s), p_ - s);
		if (p_ < end_)
			p_++;
		return t;
	}
	// The rest of the input, copied into a buffer of exactly `n` bytes (zero-filled past the end
	// of the input): a camera always hands the writers a whole frame of stride * height bytes.
	std::vector<uint8_t> frame(size_t n)
	{
		std::vector<uint8_t> buf(n, 0);
		memcpy(buf.data(), p_, std::min(n, left()));
		p_ = end_;
		return buf;
	}

private:
	const uint8_t *p_;
	const uint8_t *end_;
};

// A private scratch file under $TMPDIR, created once per process and overwritten by every input.
inline const std::string &scratch_path(const char *suffix)
{
	static std::string path;
	if (path.empty())
	{
		const char *tmp = getenv("TMPDIR");
		std::string tmpl = std::string(tmp && *tmp ? tmp : "/tmp") + "/rpicam-fuzz-XXXXXX" + suffix;
		std::vector<char> buf(tmpl.begin(), tmpl.end());
		buf.push_back(0);
		int fd = mkstemps(buf.data(), strlen(suffix));
		if (fd < 0)
			abort();
		close(fd);
		path = buf.data();
	}
	return path;
}

inline void write_file(const std::string &path, const uint8_t *data, size_t size)
{
	FILE *fp = fopen(path.c_str(), "wb");
	if (!fp)
		abort();
	if (size)
		fwrite(data, 1, size, fp);
	fclose(fp);
}

// An app whose options were parsed from `args` (one argument per line, as rpicam-still's argv).
// Returns nullptr when Parse says the app would stop there (--help, --version, --list-cameras).
// Throws whatever Parse throws on a bad option.
inline std::unique_ptr<RPiCamApp> parse_still(const std::string &args)
{
	std::vector<std::string> words { "rpicam-still" };
	size_t start = 0;
	while (start <= args.size())
	{
		size_t nl = args.find('\n', start);
		if (nl == std::string::npos)
			nl = args.size();
		if (nl > start)
			words.push_back(args.substr(start, nl - start));
		start = nl + 1;
	}
	std::vector<char *> argv;
	for (auto &w : words)
		argv.push_back(w.data());
	argv.push_back(nullptr);

	// Options::Parse setenv()s LIBCAMERA_RPI_TUNING_FILE for --tuning-file (core/options.cpp), on
	// argv or in a --config file; clear it so no input sees a variable an earlier input set.
	unsetenv("LIBCAMERA_RPI_TUNING_FILE");
	auto app = std::make_unique<RPiCamApp>(std::make_unique<StillOptions>());
	// Known upstream bug, set aside on purpose: OptsInternal::help only gets its value when boost
	// stores the parsed command line, so when parse_command_line throws on a bad argument (e.g.
	// `rpicam-still --bogus`) ~RPiCamApp reads an uninitialised bool (core/rpicam_app.cpp:109,
	// UBSan "load of value N, which is not a valid value for type 'bool'"). Almost every mutated
	// argv hits it at once, which would stop these targets from getting past option parsing.
	app->GetOptions()->Set().help = false;
	if (!app->GetOptions()->Parse(int(argv.size() - 1), argv.data()))
		return nullptr;
	return app;
}

// Frame metadata as the camera would attach it: a fuzz-chosen subset of the controls the image
// writers and --metadata read. These values come from the libcamera IPA, not from a user or a
// file, so each one is mapped into the range the IPA can report (libcamera's control_ids
// documentation and the Raspberry Pi IPA): exposure times and counters are non-negative, black
// levels are 16-bit pixel values, gains are finite and >= 1 (analogue gain bounded by the sensor,
// at most 64x on any supported sensor; digital gain a small correction on top), colour gains are
// positive, CCM coefficients lie within +/-16, lens positions are non-negative dioptres.
inline libcamera::ControlList metadata(Reader &r)
{
	using namespace libcamera;
	ControlList md(controls::controls);
	uint16_t which = r.u16();
	if (which & 1)
		md.set(controls::ExposureTime, int32_t(r.u32() & 0x7fffffff));
	if (which & 2)
		md.set(controls::AnalogueGain, 1.0f + r.u16() / 1024.0f); // [1, 65)
	if (which & 4)
		md.set(controls::DigitalGain, 1.0f + r.u16() / 16384.0f); // [1, 5)
	if (which & 8)
	{
		float g[2] = { 0.25f + r.u16() / 8192.0f, 0.25f + r.u16() / 8192.0f }; // [0.25, 8.25)
		md.set(controls::ColourGains, std::span<const float, 2>(g));
	}
	if (which & 16)
	{
		float m[9];
		for (auto &v : m)
			v = int16_t(r.u16()) / 2048.0f; // [-16, 16)
		md.set(controls::ColourCorrectionMatrix, std::span<const float, 9>(m));
	}
	if (which & 32)
	{
		int32_t bl[4];
		for (auto &v : bl)
			v = r.u16();
		md.set(controls::SensorBlackLevels, std::span<const int32_t, 4>(bl));
	}
	if (which & 64)
		md.set(controls::LensPosition, r.u16() / 1024.0f); // [0, 64) dioptres
	if (which & 128)
		md.set(controls::ColourTemperature, int32_t(r.u16())); // kelvin
	if (which & 256)
		md.set(controls::Lux, float(r.u32() & 0xffffff));
	if (which & 512)
		md.set(controls::FocusFoM, int32_t(r.u32() & 0x7fffffff));
	return md;
}

// rpicam-still --metadata (apps/rpicam_still.cpp save_metadata): writes the frame's metadata in
// the parsed --metadata-format, after the image is saved.
inline void save_metadata(StillOptions const *opts, libcamera::ControlList &md)
{
	if (opts->Get().metadata.empty())
		return;
	std::ostringstream out;
	write_metadata(out.rdbuf(), opts->Get().metadata_format, md, true);
}

} // namespace fuzz
