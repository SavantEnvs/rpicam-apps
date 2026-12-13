// PostProcessor::Read: rpicam-apps' --post-process-file JSON reader (boost property_tree), its
// "rpicam-apps"/lores section and each stage's Read(): hdr (Pwl tonemaps), motion_detect, negate,
// acoustic_focus. The stages from core-postproc.so are linked in, so they self-register exactly as
// they do when PostProcessor::LoadModules dlopen()s that module.
//
// Input: the JSON file's contents.
#include <exception>

#include "fuzz_common.hpp"

#include "core/post_processor.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	const std::string &path = fuzz::scratch_path(".json");
	fuzz::write_file(path, data, size);
	try
	{
		std::unique_ptr<RPiCamApp> app = fuzz::parse_still("");
		PostProcessor pp(app.get());
		pp.Read(path);
	}
	catch (std::exception const &)
	{
	}
	return 0;
}
