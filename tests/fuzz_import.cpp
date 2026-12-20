#include "import/importer.h"
#include <cstddef>
#include <cstdint>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t *data, std::size_t size) {
    if (size > 65536)
        return 0;
    const aeris::ImportFile files[]{{aeris::Bytes(data, data + size), false}};
    try {
        aeris::Importer::parse(files);
    } catch (const aeris::Error &) {
    }
    return 0;
}
