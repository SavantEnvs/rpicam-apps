// jpeg_save(): rpicam-still's JPEG writer, EXIF builder (--exif tag=value strings, parsed in
// image/jpeg.cpp exif_read_tag/exif_read_*), thumbnail (--thumb) and YUV->JPEG encoder.
//
// Input: rpicam-still arguments, one per line, then NUL; then a 4-byte frame header (format, width,
// height, stride padding); frame metadata (fuzz::metadata); then the frame bytes.
#include <exception>

#include <libcamera/formats.h>

#include "fuzz_common.hpp"
#include "image/image.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	using namespace libcamera;
	fuzz::Reader r(data, size);
	std::string args = r.text();

	static const PixelFormat formats[] = { formats::YUV420, formats::YUYV, formats::NV12, formats::YUV422 };
	StreamInfo info;
	info.pixel_format = formats[r.u8() % 4];
	// jpeg_save's contract: even width and height (it throws otherwise); keep frames small.
	info.width = 2 * (1 + r.u8() % 64);
	info.height = 2 * (1 + r.u8() % 64);
	unsigned int pad = 2 * (r.u8() % 16);
	bool packed = info.pixel_format == formats::YUYV;
	info.stride = (packed ? 2 * info.width : info.width) + pad;
	size_t frame_size = packed ? size_t(info.stride) * info.height
							   : size_t(info.stride) * info.height * (info.pixel_format == formats::YUV422 ? 2 : 3) / 2;

	try
	{
		std::unique_ptr<RPiCamApp> app = fuzz::parse_still(args);
		if (!app)
			return 0;
		ControlList md = fuzz::metadata(r);
		std::vector<uint8_t> frame = r.frame(frame_size);
		std::vector<std::span<uint8_t>> mem { std::span<uint8_t>(frame.data(), frame.size()) };
		jpeg_save(mem, info, md, fuzz::scratch_path(".jpg"), "imx477",
				  static_cast<StillOptions const *>(app->GetOptions()));
		fuzz::save_metadata(static_cast<StillOptions const *>(app->GetOptions()), md);
	}
	catch (std::exception const &)
	{
	}
	return 0;
}
