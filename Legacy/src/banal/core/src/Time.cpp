#include <banal/core/Time.hpp>

namespace banal {

Clock& Clock::Get() {
    static Clock instance;
    return instance;
}

} // namespace banal
