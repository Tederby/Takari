#include <ass/ass.h>
#include <mpv/client.h>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
}

namespace aegicut::media {

unsigned int libassVersion() noexcept {
    return ass_library_version();
}

unsigned long libmpvClientApiVersion() noexcept {
    return mpv_client_api_version();
}

unsigned int avcodecVersion() noexcept {
    return avcodec_version();
}

} // namespace aegicut::media
