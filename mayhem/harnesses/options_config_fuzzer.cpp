// StillOptions::Parse with "--config <file>": rpicam-still's option parser fed a config file
// (boost program_options parse_config_file, then the hand-written parsers for --mode, --roi,
// --awbgains, --ccm, --preview, --thumb, --shutter, --bitrate, enum names, ...).
//
// Input: the config file's contents.
#include <exception>

#include "fuzz_common.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	const std::string &path = fuzz::scratch_path(".conf");
	fuzz::write_file(path, data, size);
	try
	{
		fuzz::parse_still("--config\n" + path);
	}
	catch (std::exception const &)
	{
	}
	return 0;
}
