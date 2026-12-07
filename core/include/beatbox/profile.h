#pragma once

#include "beatbox/types.h"

#include <array>
#include <memory>
#include <string>
#include <string_view>

namespace beatbox {

// The user's vocabulary: voice descriptors with the drum the user chose for them. Pure data, no files.
// A default-constructed, cleared or moved-from Profile is empty and valid.
class Profile {
public:
    Profile() noexcept;
    Profile(const Profile&);
    Profile(Profile&&) noexcept;
    Profile& operator=(const Profile&);
    Profile& operator=(Profile&&) noexcept;
    ~Profile();

    void learn(const Descriptor& voice, Drum drum, float weight = 1);
    // Takes back a learn(voice, drum, weight): removes up to `weight` from the entry that learn reinforced. What that
    // learn weakened stays weakened.
    void unlearn(const Descriptor& voice, Drum drum, float weight);
    std::array<float, kDrumCount> match(const Descriptor& voice) const; // 0..1 per drum, indexed by Drum
    std::string toJson() const;
    static Profile fromJson(std::string_view json); // empty profile on malformed or unknown-version input
    void clear() noexcept;
    bool empty() const noexcept;

private:
    struct Impl; // defined in core/src/profile/
    std::unique_ptr<Impl> impl;
};

}
