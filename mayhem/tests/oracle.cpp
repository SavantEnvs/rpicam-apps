// Functional oracle for rpicam-apps' camera-free library API: option and config-file parsing,
// post-processing JSON, and the JPEG/DNG/PNG/BMP/YUV writers, each checked against known output.
// Prints "PASS <name>" / "FAIL <name>: <why>" per test; mayhem/test.sh counts them.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include <libcamera/control_ids.h>
#include <libcamera/formats.h>

#include "core/rpicam_app.hpp"

#include "core/post_processor.hpp"
#include "core/still_options.hpp"
#include "image/image.hpp"

using namespace libcamera;

static std::string tmpdir()
{
	const char *t = getenv("TMPDIR");
	return t && *t ? t : "/tmp";
}

static std::string slurp(const std::string &path)
{
	std::ifstream f(path, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(f), {});
}

static std::unique_ptr<RPiCamApp> parse(std::vector<std::string> words)
{
	words.insert(words.begin(), "rpicam-still");
	std::vector<char *> argv;
	for (auto &w : words)
		argv.push_back(w.data());
	argv.push_back(nullptr);
	auto app = std::make_unique<RPiCamApp>(std::make_unique<StillOptions>());
	if (!app->GetOptions()->Parse(int(argv.size() - 1), argv.data()))
		throw std::runtime_error("Parse returned false");
	return app;
}

static const StillOptions *still(RPiCamApp &app)
{
	return static_cast<const StillOptions *>(app.GetOptions());
}

static int failed = 0;

static void check(const char *name, const std::function<std::string()> &fn)
{
	std::string why;
	try
	{
		why = fn();
	}
	catch (std::exception const &e)
	{
		why = std::string("exception: ") + e.what();
	}
	if (why.empty())
		std::cout << "PASS " << name << std::endl;
	else
	{
		std::cout << "FAIL " << name << ": " << why << std::endl;
		failed++;
	}
}

int main()
{
	std::string dir = tmpdir() + "/rpicam-oracle-" + std::to_string(getpid());
	if (system(("mkdir -p '" + dir + "'").c_str()))
		return 2;

	check("cli_options", [] {
		auto app = parse({ "-q", "42", "--thumb", "64:48:30", "--width", "640", "--shutter", "10ms" });
		auto &o = still(*app)->Get();
		if (o.quality != 42)
			return std::string("quality ") + std::to_string(o.quality);
		if (o.thumb_width != 64 || o.thumb_height != 48 || o.thumb_quality != 30)
			return std::string("thumb ") + std::to_string(o.thumb_width) + "x" + std::to_string(o.thumb_height);
		if (o.width != 640)
			return std::string("width ") + std::to_string(o.width);
		if (o.shutter.get<std::chrono::microseconds>() != 10000)
			return std::string("shutter ") + std::to_string(o.shutter.get<std::chrono::microseconds>());
		return std::string();
	});

	check("config_file", [&] {
		std::string conf = dir + "/still.conf";
		std::ofstream(conf) << "quality=55\nexif=IFD0.Artist=oracle\nencoding=png\nawbgains=1.5,2.25\n";
		auto app = parse({ "--config", conf });
		auto &o = still(*app)->Get();
		if (o.quality != 55)
			return std::string("quality ") + std::to_string(o.quality);
		if (o.exif.size() != 1 || o.exif[0] != "IFD0.Artist=oracle")
			return std::string("exif");
		if (o.encoding != "png")
			return std::string("encoding ") + o.encoding;
		if (o.awb_gain_r != 1.5f || o.awb_gain_b != 2.25f)
			return std::string("awbgains");
		return std::string();
	});

	check("bad_option_rejected", [] {
		try
		{
			parse({ "--hdr", "bogus" });
		}
		catch (std::exception const &)
		{
			return std::string();
		}
		return std::string("--hdr bogus accepted");
	});

	check("postproc_lores", [&] {
		std::string js = dir + "/pp.json";
		std::ofstream(js) << R"({"rpicam-apps": {"lores": {"width": 64, "height": 48}}})";
		auto app = parse({});
		PostProcessor pp(app.get());
		pp.Read(js);
		auto &o = still(*app)->Get();
		if (o.lores_width != 64 || o.lores_height != 48)
			return std::string("lores ") + std::to_string(o.lores_width) + "x" + std::to_string(o.lores_height);
		return std::string();
	});

	// A 4x2 YUV420 frame: Y = 0..7, U = 100,101, V = 200,201.
	std::vector<uint8_t> yuv { 0, 1, 2, 3, 4, 5, 6, 7, 100, 101, 200, 201 };
	StreamInfo yinfo;
	yinfo.width = 4;
	yinfo.height = 2;
	yinfo.stride = 4;
	yinfo.pixel_format = formats::YUV420;

	check("yuv420_save", [&] {
		auto app = parse({ "-e", "yuv420" });
		std::string out = dir + "/f.yuv";
		std::vector<std::span<uint8_t>> mem { std::span<uint8_t>(yuv.data(), yuv.size()) };
		yuv_save(mem, yinfo, out, still(*app));
		std::string got = slurp(out);
		if (got != std::string(yuv.begin(), yuv.end()))
			return std::string("output differs, ") + std::to_string(got.size()) + " bytes";
		return std::string();
	});

	check("jpeg_save_exif", [&] {
		auto app = parse({ "--thumb", "none", "--exif", "IFD0.Artist=oracle-artist" });
		std::string out = dir + "/f.jpg";
		std::vector<uint8_t> frame(16 * 16 * 3 / 2, 128);
		StreamInfo info;
		info.width = info.height = info.stride = 16;
		info.pixel_format = formats::YUV420;
		ControlList md(controls::controls);
		md.set(controls::ExposureTime, 10000);
		md.set(controls::AnalogueGain, 2.0f);
		std::vector<std::span<uint8_t>> mem { std::span<uint8_t>(frame.data(), frame.size()) };
		jpeg_save(mem, info, md, out, "oracle-cam", still(*app));
		std::string got = slurp(out);
		if (got.size() < 4 || got.compare(0, 2, "\xff\xd8") || got.compare(got.size() - 2, 2, "\xff\xd9"))
			return std::string("not a JPEG");
		if (got.find("Exif") == std::string::npos || got.find("oracle-artist") == std::string::npos ||
			got.find("oracle-cam") == std::string::npos)
			return std::string("EXIF tags missing");
		return std::string();
	});

	check("bmp_save", [&] {
		auto app = parse({ "-e", "bmp" });
		std::string out = dir + "/f.bmp";
		std::vector<uint8_t> rgb(2 * 2 * 3);
		for (size_t i = 0; i < rgb.size(); i++)
			rgb[i] = uint8_t(10 * i);
		StreamInfo info;
		info.width = info.height = 2;
		info.stride = 6;
		info.pixel_format = formats::RGB888;
		std::vector<std::span<uint8_t>> mem { std::span<uint8_t>(rgb.data(), rgb.size()) };
		bmp_save(mem, info, out, still(*app));
		std::string got = slurp(out);
		if (got.compare(0, 2, "BM"))
			return std::string("no BM magic");
		// 54-byte header + 2 rows of 6 pixel bytes padded to 8; pixel bytes follow the header.
		if (got.size() != 70)
			return std::string("size ") + std::to_string(got.size());
		if (std::string(got.begin() + 54, got.end()).find(std::string("\x1e\x28\x32", 3)) == std::string::npos)
			return std::string("pixels missing");
		return std::string();
	});

	check("png_save", [&] {
		auto app = parse({ "-e", "png" });
		std::string out = dir + "/f.png";
		std::vector<uint8_t> rgb(4 * 4 * 3, 77);
		StreamInfo info;
		info.width = info.height = 4;
		info.stride = 12;
		info.pixel_format = formats::BGR888;
		std::vector<std::span<uint8_t>> mem { std::span<uint8_t>(rgb.data(), rgb.size()) };
		png_save(mem, info, out, still(*app));
		std::string got = slurp(out);
		if (got.compare(0, 8, "\x89PNG\r\n\x1a\n"))
			return std::string("no PNG signature");
		if (got.compare(12, 4, "IHDR") || got[19] != 4 || got[23] != 4)
			return std::string("bad IHDR");
		return std::string();
	});

	check("dng_save", [&] {
		auto app = parse({});
		std::string out = dir + "/f.dng";
		std::vector<uint8_t> raw(32 * 2 * 2, 0x40);
		StreamInfo info;
		info.width = 32;
		info.height = 2;
		info.stride = 64;
		info.pixel_format = formats::SRGGB16;
		ControlList md(controls::controls);
		md.set(controls::ExposureTime, 20000);
		std::vector<std::span<uint8_t>> mem { std::span<uint8_t>(raw.data(), raw.size()) };
		dng_save(mem, info, md, out, "oracle-cam", still(*app));
		std::string got = slurp(out);
		if (got.compare(0, 4, std::string("II*\0", 4)) && got.compare(0, 4, std::string("MM\0*", 4)))
			return std::string("not a TIFF");
		if (got.find("oracle-cam") == std::string::npos)
			return std::string("model tag missing");
		return std::string();
	});

	if (system(("rm -rf '" + dir + "'").c_str()))
		return 2;
	return failed ? 1 : 0;
}
