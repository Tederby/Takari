extern "C" {
#include <luajit.h>
}

namespace aegicut::automation {

const char* luajitVersion() noexcept {
    return LUAJIT_VERSION;
}

} // namespace aegicut::automation
