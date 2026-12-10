#pragma once

#include <stdint.h>

#include "growth_stage.h"

namespace aquarium {

constexpr int kWidth = 240;
constexpr int kHeight = 240;
constexpr int kPaletteSize = 32;

enum class Species : uint8_t { Fish = 0, Jellyfish = 1, Seahorse = 2, Octopus = 3 };

struct Tilt {
    float x;
    float y;
};

struct Acceleration {
    float x, y, z; // Virtual AIO axes, in g.
};

// All components are normalized strengths in the inclusive range [0, 1].
struct AmbienceInput {
    float quiet;
    float music;
    float beat;
    AmbienceInput(float quietValue = 0, float musicValue = 0, float beatValue = 0)
        : quiet(quietValue), music(musicValue), beat(beatValue) {}
};

enum class VisualEffect : uint8_t {
    Startle = 0,
    Clap = 1,
};

class MotionInput {
public:
    bool sample(float seconds, Acceleration acceleration);
    Tilt tilt() const { return tilt_; }

private:
    Tilt tilt_ = {};
    Acceleration previous_ = {};
    float impulse_ = 0;
    float startup_ = 0;
    float impulseAge_ = 1;
    unsigned reversals_ = 0;
};

enum class AquariumEvent : uint8_t {
    None = 0,
    Jellyfish = 1,
    Sardines = 2,
    Starfish = 3,
    Storm = 4,
    CoralBloom = 5,
    BubbleRing = 6,
};

struct FishColors {
    uint8_t bodyPalette;
    uint8_t finVariant;
    FishColors(uint8_t body = 0, uint8_t fin = 0) : bodyPalette(body), finVariant(fin) {}
};

struct AquariumEventStatus {
    AquariumEvent current = AquariumEvent::None;
    AquariumEvent last = AquariumEvent::None;
    uint32_t remainingMs = 0;
    uint32_t nextInMs = 0;
    uint32_t started = 0;
    uint32_t completed = 0;
    uint16_t counts[6] = {};
};

class Aquarium {
public:
    Aquarium() { reset(0); }
    void reset(uint32_t seed);
    bool shake(float x);  // Release exactly one pellet.
    uint32_t eaten() const { return eaten_; }
    int fishCount() const { return activeFish_; }
    bool addFish();
    bool removeFish(int index);
    bool scoopFish();
    bool scoopBusy() const { return scoop_.active; }
    uint32_t fishRevision() const { return fishRevision_; }
    int pelletCount() const;
    void sceneShake(int& x, int& y) const;
    uint32_t meals(int index) const;
    GrowthStage stage(int index) const;
    GrowthStage displayStage(int index) const;
    Species species(int index) const;
    bool setSpecies(int index, Species value);
    FishColors fishColors(int index) const;
    bool setFishColors(int index, FishColors colors);
    void setMeals(const uint32_t values[], int count);
    bool consumeGrowthDirty();
    AquariumEventStatus eventStatus() const;
    bool setAmbience(AmbienceInput input);
    bool triggerVisualEffect(VisualEffect effect, float strength = 1.0f);
    void triggerRandomEvent();
    // Tilt components are angles in radians in the rendered tank's coordinate system.
    void update(float seconds, Tilt tilt);
    void draw(uint8_t* pixels) const;

private:
    friend class RenderInterpolator; // Read-only display snapshots; never update gameplay.
    static constexpr int kColumns = 42;
    static constexpr int kPellets = 8;
    static constexpr int kMaxFish = 17;

    struct Water {
        float depth[kColumns];
        float speed[kColumns + 1];
        float rise[kColumns];

        void reset();
        void step(float dt, Tilt tilt);
        void splash(float x, float force);
        float surface(float x) const;
        float horizontal(float x, float y) const;
        float vertical(float x, float y) const;
    };

    struct Fish {
        float x;
        float y;
        float vx;
        float vy;
        float radius;
        float halfWidth;
        float halfHeight;
        float biteTime;
        float goalX;
        float goalY;
        float cruise;
        float routeFor;
        float reactIn;
        float pursueFor;
        float swimPhase;
        float kickPhase;
        float yieldingFor;
        int facing;
        int target;
        int biteSide;
        int following;
        uint8_t body;
        uint8_t fin;
        uint8_t bodyPalette;
        uint8_t finVariant;
        uint32_t meals;
        GrowthStage stage;
        Species species;
        float transitionFor;
        float growthFromScale;
        float falling;  // >0 while dropping into the water from above
    };

    struct CatchBubble { float x=0,y=0,life=0,rise=0; };

    struct Bubble {
        float x;
        float y;
        float rise;
        float phase;
        uint8_t size;
    };

    enum class PelletState : uint8_t { Empty, Pending, Dry, Wet };

    struct Pellet {
        float x, y, vx, vy;
        float age, sink;
        PelletState state;
    };

    struct Bite {
        float x, y, remaining;
    };

    struct SplashDrop {
        float x, y, vx, vy;
        uint8_t life;
    };

    struct Steering {
        float vx, vy;
    };

    struct EventState {
        AquariumEvent kind = AquariumEvent::None;
        AquariumEvent last = AquariumEvent::None;
        uint32_t seed = 0;
        float age = 0;
        float duration = 0;
        float nextIn = 0;
        float x = 0;
        float y = 0;
        int8_t direction = 1;
        uint8_t variant = 0;
        uint8_t bag[6] = {};
        uint8_t bagPosition = 6;
        uint32_t started = 0;
        uint32_t completed = 0;
        uint16_t counts[6] = {};
    };

    struct EffectState {
        float scrambleFor = 0;
        float scrambleCooldown = 0;
        float startleFor = 0;
        float startleStrength = 0;
        float startleCooldown = 0;
        float clapAge = 0;
        float clapFor = 0;
        float clapCooldown = 0;
        float clapX = 0;
        float clapY = 0;
        float clapStrength = 0;
        uint8_t clapVariant = 0;
    };

    struct ScoopState {
        Fish fish{};  // Detached visual copy, never participates in simulation/meals.
        float age = 0;
        int style = 0;
        GrowthStage shown = GrowthStage::Fry;
        bool active = false, lifted = false;
    };

    void step(Tilt tilt);
    void resetEvents(uint32_t seed);
    void stepEvent();
    void beginEvent(AquariumEvent kind);
    void finishEvent();
    void refillEventBag();
    float eventRandom();
    void resetBubble(int index, bool scatter);
    void movePellets();
    void spawnSplash(float x, float y);
    void assignFood();
    void scatterFish(float x, float strength, bool preserveFood);
    void chooseRoute(int index);
    void applyStage(int index, GrowthStage stage, bool animate);
    int findLeader(int index) const;
    void steerAroundNeighbors(Steering (&steering)[kMaxFish]);
    void breakAway(Fish& fish, const Fish& neighbor, float awayX, float awayY);
    void swim(int index, Steering steering);
    float minFishY(const Fish& fish, float x) const;
    float maxFishY(const Fish& fish) const;
    float random();

    ScoopState scoop_;
    Water water_;
    Fish fish_[kMaxFish];
    float closeFor_[kMaxFish][kMaxFish];
    Bubble bubbles_[20];
    CatchBubble catchBubbles_[6];
    Pellet pellets_[kPellets];
    Bite bites_[kMaxFish];
    SplashDrop splashes_[16];
    uint32_t fishRevision_ = 1;
    int activeFish_ = 3;
    uint32_t randomState_;
    uint32_t eaten_;
    bool growthDirty_;
    float time_;
    float remainder_;
    float searchIn_;
    float shakeCooldown_;
    float tiltAgitation_;
    uint8_t foodPriority_;
    Tilt tilt_;
    AmbienceInput ambience_;
    EventState event_;
    EffectState effect_;
    uint32_t eventRandomState_ = 0;
};

extern const uint16_t kPalette[kPaletteSize];

}  // namespace aquarium
