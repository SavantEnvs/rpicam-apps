// dng_save(): rpicam-still --raw's DNG writer: Bayer/mono format lookup, CSI-2 10/12-bit and PiSP
// compressed unpacking, black level / white balance / colour matrix maths from the frame metadata,
// thumbnail and libtiff output.
//
// Input: rpicam-still arguments, one per line, then NUL; then a 4-byte frame header (format, width,
// height, stride padding); frame metadata (fuzz::metadata); then the frame bytes.
#include <exception>

#include <libcamera/formats.h>

#include "fuzz_common.hpp"
#include "image/image.hpp"

namespace
{
struct Fmt
{
	libcamera::PixelFormat fmt;
	unsigned int bits; // bits per pixel in memory; 0 = PiSP compressed (8)
	bool packed;
};
} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	using namespace libcamera;
	fuzz::Reader r(data, size);
	std::string args = r.text();

	static const Fmt fmts[] = {
		{ formats::SRGGB10_CSI2P, 10, true }, { formats::SGBRG12_CSI2P, 12, true }, { formats::SBGGR10, 16, false },
		{ formats::SGRBG12, 16, false },	  { formats::SRGGB16, 16, false },		{ formats::RGGB_PISP_COMP1, 8, false },
		{ formats::BGGR_PISP_COMP1, 8, false }, { formats::R10_CSI2P, 10, true },	{ formats::R12_CSI2P, 12, true },
		{ formats::R16, 16, false },		  { formats::MONO_PISP_COMP1, 8, false }, { formats::YUV420, 8, false },
	};
	const Fmt &f = fmts[r.u8() % (sizeof(fmts) / sizeof(fmts[0]))];
	StreamInfo info;
	info.pixel_format = f.fmt;
	// Sensor frames: width a multiple of 16 (the unpackers and the PiSP decompressor work in
	// 8-pixel blocks), even height; stride is at least one packed row, as libcamera allocates it.
	info.width = 16 * (1 + r.u8() % 16);
	info.height = 2 * (1 + r.u8() % 32);
	info.stride = info.width * f.bits / 8 + 16 * (r.u8() % 4);

	try
	{
		std::unique_ptr<RPiCamApp> app = fuzz::parse_still(args);
		if (!app)
			return 0;
		ControlList md = fuzz::metadata(r);
		std::vector<uint8_t> frame = r.frame(size_t(info.stride) * info.height);
		std::vector<std::span<uint8_t>> mem { std::span<uint8_t>(frame.data(), frame.size()) };
		dng_save(mem, info, md, fuzz::scratch_path(".dng"), "imx477",
				 static_cast<StillOptions const *>(app->GetOptions()));
		fuzz::save_metadata(static_cast<StillOptions const *>(app->GetOptions()), md);
	}
	catch (std::exception const &)
	{
	}
	return 0;
}
