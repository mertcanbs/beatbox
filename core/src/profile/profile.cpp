#include "beatbox/profile.h"

namespace beatbox {

// Stub: remembers nothing. impl is null while the profile is empty; learn() creates it.
struct Profile::Impl {};

Profile::Profile() noexcept = default;
Profile::Profile(const Profile& other) : impl(other.impl ? std::make_unique<Impl>(*other.impl) : nullptr) {}
Profile::Profile(Profile&&) noexcept = default;
Profile& Profile::operator=(const Profile& other) {
    if (this != &other)
        impl = other.impl ? std::make_unique<Impl>(*other.impl) : nullptr;
    return *this;
}
Profile& Profile::operator=(Profile&&) noexcept = default;
Profile::~Profile() = default;

void Profile::learn(const Descriptor&, Drum, float) {}

std::array<float, kDrumCount> Profile::match(const Descriptor&) const { return {}; }

std::string Profile::toJson() const { return R"({"version":1,"entries":[]})"; }

Profile Profile::fromJson(std::string_view) { return {}; }

void Profile::clear() noexcept { impl.reset(); }

bool Profile::empty() const noexcept { return true; }

}
