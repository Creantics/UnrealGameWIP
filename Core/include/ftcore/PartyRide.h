#pragma once
// PartyRide: the followers while the lead rides a vehicle (a van, a rail bike, a skiff, a drive).
//
// Aboard, the followers are hidden and not walked: no trail is pushed and no follower is placed, so none walks the
// road beside the vehicle or shows at the roadside. When the lead gets out, they are set down at their slots beside it
// the way a scene start sets them down (spawned at the lead, each slot taken from a fresh trail behind its facing),
// and the follow goes on from there.
//
// RideWatch counts each ride for the run line the New Game form reads: the frames ridden and the follower frames
// shown while riding (one per follower visible on a frame), which must be 0.
//
//   ftcore::RideWatch ride;
//   ride.begin();                       // boarding
//   ride.frame(shownFollowers);         // each frame aboard
//   const ftcore::RideTally t = ride.end(); // getting out: t.frames, t.shownFrames
//
// Header-only, no allocation.

#include <cstdint>

namespace ftcore {

enum class FollowerMode : std::uint8_t {
    Walk,   // placed on the trail behind the lead
    Held,   // a scene or a fight holds them where they stand
    Riding, // the lead is in a vehicle: hidden, not walked
};

inline FollowerMode followerMode(bool riding, bool held) {
    if (riding) return FollowerMode::Riding;
    return held ? FollowerMode::Held : FollowerMode::Walk;
}

// Whether a follower is hidden: always while the lead rides; otherwise when the party is hidden (P or LB) or the
// follower stands between the camera and the lead.
inline bool followerHidden(FollowerMode mode, bool partyHidden, bool inLens) {
    return mode == FollowerMode::Riding || partyHidden || inLens;
}

// Whether the followers are walked (the trail pushed and each placed) this frame.
inline bool followersWalked(FollowerMode mode) { return mode == FollowerMode::Walk; }

struct RideTally {
    int frames = 0;      // frames ridden
    int shownFrames = 0; // follower frames shown while riding (one per follower visible on a frame)
    int rides = 0;       // rides so far, this one included
};

class RideWatch {
public:
    bool riding() const { return riding_; }
    const RideTally& tally() const { return tally_; }

    // Boarding. A second begin while riding is the same ride: nothing restarts.
    void begin() {
        if (riding_) return;
        riding_ = true;
        tally_.frames = 0;
        tally_.shownFrames = 0;
        ++tally_.rides;
    }

    // One frame aboard, with the number of followers visible on it (a negative count is none). Not riding: nothing.
    void frame(int shownFollowers) {
        if (!riding_) return;
        ++tally_.frames;
        if (shownFollowers > 0) tally_.shownFrames += shownFollowers;
    }

    // Getting out: the ride's tally. Not riding: the last tally as it stands.
    RideTally end() {
        riding_ = false;
        return tally_;
    }

private:
    bool riding_ = false;
    RideTally tally_{};
};

} // namespace ftcore
