#include "sha256.hpp"
#include "sha256_digest.hpp"

namespace pipelang::native {

std::string symbolName(const std::string& prefix, const std::string& value) {
    return prefix + hash::sha256(value).substr(0, 24);
}

}
