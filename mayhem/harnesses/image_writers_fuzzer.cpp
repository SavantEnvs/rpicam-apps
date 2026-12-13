// png_save / bmp_save / yuv_save: rpicam-still's -e png|bmp|yuv420|rgb|rgb48 writers.
//
// Input: rpicam-still arguments, one per line, then NUL (e.g. "-e\nrgb48" picks the yuv_save
// encoding); then a 4-byte header (YUV variant, width, height, stride padding); then the frame.
//
// The writer and the frame's pixel format follow the parsed encoding exactly as rpicam-still does:
// apps/rpicam_still.cpp save_images() picks the writer, and event_loop() turns the encoding into
// still flags that RPiCamApp::ConfigureStill / ConfigureZsl (core/rpicam_app.cpp) map to the
// stream's pixel format. The writers trust that pairing (rgb_save writes 3 or 6 bytes per pixel
// depending only on the encoding), so the harness must not hand them a format the app can't.
#include <exception>

#include <libcamera/formats.h>

#include "fuzz_common.hpp"
#include "image/image.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	using namespace libcamera;
	fuzz::Reader r(data, size);
	std::string args = r.text();

	// With the default YUV420 request, the pipeline may still hand back a packed YUYV stream.
	bool yuyv = r.u8() & 1;
	StreamInfo info;
	info.width = 2 * (1 + r.u8() % 64);
	info.height = 2 * (1 + r.u8() % 64);
	unsigned int pad = 2 * (r.u8() % 16);

	try
	{
		std::unique_ptr<RPiCamApp> app = fuzz::parse_still(args);
		if (!app)
			return 0;
		StillOptions const *opts = static_cast<StillOptions const *>(app->GetOptions());
		const std::string &enc = opts->Get().encoding;

		unsigned int bpp;
		if (enc == "rgb24" || enc == "png")
			info.pixel_format = formats::BGR888, bpp = 3;
		else if (enc == "bmp")
			info.pixel_format = formats::RGB888, bpp = 3;
		else if (enc == "rgb48" && !opts->Get().zsl) // ConfigureZsl has no BGR48 case: YUV420
			info.pixel_format = formats::BGR161616, bpp = 6;
		else if (yuyv)
			info.pixel_format = formats::YUYV, bpp = 2;
		else
			info.pixel_format = formats::YUV420, bpp = 1;
		info.stride = info.width * bpp + pad;
		size_t frame_size = size_t(info.stride) * info.height;
		if (info.pixel_format == formats::YUV420)
			frame_size = frame_size * 3 / 2; // planar 4:2:0

		std::vector<uint8_t> frame = r.frame(frame_size);
		std::vector<std::span<uint8_t>> mem { std::span<uint8_t>(frame.data(), frame.size()) };
		if (enc == "jpg")
			return 0; // jpeg_save: jpeg-save-fuzzer
		else if (enc == "png")
			png_save(mem, info, fuzz::scratch_path(".png"), opts);
		else if (enc == "bmp")
			bmp_save(mem, info, fuzz::scratch_path(".bmp"), opts);
		else
			yuv_save(mem, info, fuzz::scratch_path(".yuv"), opts);
	}
	catch (std::exception const &)
	{
	}
	return 0;
}
