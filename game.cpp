#include "raylib.h"
#include "raymath.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

enum class EnemyType {
    SKIRMISHER, // Skitter-Claw / Acid-Spitter
    FLANKER,    // Sidestep-Crab / Venom-Flanker
    BRUISER,    // Iron-Shell / Magma-Mortar
    COMMANDER   // Claw Lord (Wave 5, 10, 15... miniboss)
};

enum class EnemyState {
    CHASE,
    WINDUP,
    ATTACK,
    RECOVERY,
    STAGGER
};

enum class PowerUpId {
    COUNTER_SURGE,
    TEMPEST_DASH,
    HEAVY_IMPACT,
    BLADE_TEMPO,
    VITALITY_SURGE,
    SPARK_VAMPIRISM,
    COUNT
};

enum class SuperUpgradeId {
    LASER_AXE,
    INFERNO_THRUSTER,
    DEFENSE_DRONE,
    COUNT
};

struct PowerUpCard {
    PowerUpId id;
    const char* title;
    const char* statLine;
    Color accent;
};

struct SuperUpgradeCard {
    SuperUpgradeId id;
    const char* title;
    const char* statLine;
    Color accent;
};

struct BuildState {
    int stacks[(int)PowerUpId::COUNT] = {0};
    int superStacks[(int)SuperUpgradeId::COUNT] = {0};

    int Get(PowerUpId id) const {
        return stacks[(int)id];
    }

    void Add(PowerUpId id) {
        stacks[(int)id]++;
    }

    int GetSuper(SuperUpgradeId id) const {
        return superStacks[(int)id];
    }

    void AddSuper(SuperUpgradeId id) {
        superStacks[(int)id]++;
    }

    void Reset() {
        for (int i = 0; i < (int)PowerUpId::COUNT; ++i) {
            stacks[i] = 0;
        }
        for (int i = 0; i < (int)SuperUpgradeId::COUNT; ++i) {
            superStacks[i] = 0;
        }
    }
};

struct SynthAudio {
    bool ready = false;
    bool muted = false;
    Sound swing;
    Sound axeSwing;
    Sound hitLight;
    Sound hitHeavy;
    Sound counterChime;
    Sound dashWhoosh;
    Sound fireRing;
    Sound droneBolt;
    Sound healPickup;
    Sound upgradeChime;
    Sound bossAlert;
    Sound gameOverTone;

    static uint32_t NextRng(uint32_t& state) {
        state = state * 1664525u + 1013904223u;
        return state;
    }

    static Sound BuildSweepSound(float startFreq, float endFreq, float duration, float noiseMix,
                                 bool squareWave, float gain, uint32_t seed) {
        const unsigned int sampleRate = 44100;
        unsigned int sampleCount = (unsigned int)(sampleRate * duration);
        if (sampleCount < 1) sampleCount = 1;

        std::vector<int16_t> pcm(sampleCount, 0);
        uint32_t rng = seed;
        float phase = 0.0f;

        for (unsigned int i = 0; i < sampleCount; ++i) {
            float t = (float)i / (float)sampleCount;
            float env = powf(1.0f - t, 1.55f);
            float freq = startFreq + (endFreq - startFreq) * t;
            phase += freq / (float)sampleRate;
            if (phase >= 1.0f) phase -= floorf(phase);

            float tone = squareWave ? ((phase < 0.5f) ? 1.0f : -1.0f)
                                    : sinf(2.0f * PI * phase);
            float noise = ((float)(NextRng(rng) & 0xFFFFu) / 32768.0f) - 1.0f;
            float sample = ((1.0f - noiseMix) * tone + noiseMix * noise) * env * gain;
            sample = Clamp(sample, -1.0f, 1.0f);
            pcm[i] = (int16_t)(sample * 32767.0f);
        }

        Wave w = {};
        w.frameCount = sampleCount;
        w.sampleRate = sampleRate;
        w.sampleSize = 16;
        w.channels = 1;
        size_t bytes = sampleCount * sizeof(int16_t);
        w.data = MemAlloc((int)bytes);
        memcpy(w.data, pcm.data(), bytes);

        Sound s = LoadSoundFromWave(w);
        UnloadWave(w);
        return s;
    }

    static Sound BuildDualToneSound(float f1, float f2, float halfDur, bool ascending,
                                    float gain, uint32_t seed) {
        const unsigned int sampleRate = 44100;
        unsigned int halfCount = (unsigned int)(sampleRate * halfDur);
        if (halfCount < 1) halfCount = 1;
        unsigned int totalCount = halfCount * 2;

        std::vector<int16_t> pcm(totalCount, 0);
        uint32_t rng = seed;
        float phase = 0.0f;

        for (unsigned int i = 0; i < totalCount; ++i) {
            bool secondHalf = (i >= halfCount);
            float localT = secondHalf ? (float)(i - halfCount) / (float)halfCount
                                      : (float)i / (float)halfCount;
            float env = (1.0f - localT * 0.75f) * (secondHalf ? (1.0f - localT * 0.55f) : 1.0f);
            float freq = secondHalf ? f2 : f1;
            if (!ascending && secondHalf) freq = f2 * (1.0f - 0.15f * localT);

            phase += freq / (float)sampleRate;
            if (phase >= 1.0f) phase -= floorf(phase);

            float sq = (phase < 0.5f) ? 0.75f : -0.75f;
            float tri = 2.0f * fabsf(2.0f * phase - 1.0f) - 1.0f;
            float noise = (((float)(NextRng(rng) & 0xFFFFu) / 32768.0f) - 1.0f) * 0.08f;
            float sample = (0.65f * sq + 0.35f * tri + noise) * env * gain;
            sample = Clamp(sample, -1.0f, 1.0f);
            pcm[i] = (int16_t)(sample * 32767.0f);
        }

        Wave w = {};
        w.frameCount = totalCount;
        w.sampleRate = sampleRate;
        w.sampleSize = 16;
        w.channels = 1;
        size_t bytes = totalCount * sizeof(int16_t);
        w.data = MemAlloc((int)bytes);
        memcpy(w.data, pcm.data(), bytes);

        Sound s = LoadSoundFromWave(w);
        UnloadWave(w);
        return s;
    }

    void Init() {
        InitAudioDevice();
        ready = IsAudioDeviceReady();
        if (!ready) return;

        swing        = BuildSweepSound(520.0f, 130.0f, 0.11f, 0.55f, false, 0.34f, 101u);
        axeSwing     = BuildSweepSound(290.0f, 68.0f,  0.17f, 0.62f, true,  0.42f, 202u);
        hitLight     = BuildSweepSound(210.0f, 55.0f,  0.09f, 0.45f, true,  0.42f, 303u);
        hitHeavy     = BuildSweepSound(160.0f, 36.0f,  0.16f, 0.50f, true,  0.52f, 404u);
        counterChime = BuildDualToneSound(587.33f, 987.77f, 0.075f, true, 0.46f, 505u);
        dashWhoosh   = BuildSweepSound(360.0f, 110.0f, 0.14f, 0.78f, false, 0.35f, 606u);
        fireRing     = BuildSweepSound(185.0f, 58.0f,  0.24f, 0.85f, true,  0.38f, 707u);
        droneBolt    = BuildSweepSound(940.0f, 320.0f, 0.065f, 0.10f, true, 0.24f, 808u);
        healPickup   = BuildDualToneSound(523.25f, 783.99f, 0.07f, true, 0.36f, 909u);
        upgradeChime = BuildDualToneSound(440.0f, 880.0f, 0.09f, true, 0.42f, 1010u);
        bossAlert    = BuildDualToneSound(146.83f, 98.0f, 0.18f, false, 0.50f, 1111u);
        gameOverTone = BuildDualToneSound(293.66f, 130.81f, 0.22f, false, 0.48f, 1212u);
    }

    void Shutdown() {
        if (!ready) return;
        UnloadSound(swing);
        UnloadSound(axeSwing);
        UnloadSound(hitLight);
        UnloadSound(hitHeavy);
        UnloadSound(counterChime);
        UnloadSound(dashWhoosh);
        UnloadSound(fireRing);
        UnloadSound(droneBolt);
        UnloadSound(healPickup);
        UnloadSound(upgradeChime);
        UnloadSound(bossAlert);
        UnloadSound(gameOverTone);
        CloseAudioDevice();
        ready = false;
    }

    void Play(Sound s, float pitch = 1.0f) const {
        if (!ready || muted) return;
        SetSoundPitch(s, pitch);
        PlaySound(s);
    }
};

struct Enemy {
    const char* name = "Skitter-Claw";
    Vector2 pos;
    Vector2 vel = {0.0f, 0.0f};
    float radius = 18.0f;
    int hp = 50;
    int maxHp = 50;
    float speed = 120.0f;

    EnemyType type = EnemyType::SKIRMISHER;
    bool isRanged = false;
    float flankSign = 1.0f;
    float triggerRange = 68.0f;
    float windupDuration = 0.54f;
    float attackDuration = 0.18f;
    float lungeSpeed = 305.0f;
    float recoveryDuration = 0.62f;
    float staggerResist = 0.75f;
    float knockbackResist = 0.90f;

    EnemyState state = EnemyState::CHASE;
    float stateTimer = 0.0f;
    float attackCooldown = 0.0f;
    float hitFlashTimer = 0.0f;
    Vector2 attackDir = {1.0f, 0.0f};
    bool hasDealtDamage = false;
    bool hitThisSwing = false;
};

struct EnemyProjectile {
    Vector2 pos;
    Vector2 vel;
    float radius = 6.5f;
    int damage = 12;
    Color color = ORANGE;
    float life = 3.2f;
};

struct FireRingZone {
    Vector2 pos;
    float radius = 78.0f;
    int tickDamage = 9;
    float tickTimer = 0.0f;
    float tickInterval = 0.28f;
    float timer = 0.0f;
    float maxTimer = 1.85f;
};

struct DroneBolt {
    Vector2 pos;
    Vector2 vel;
    float radius = 5.0f;
    int damage = 18;
    float life = 1.2f;
};

struct DamagePopup {
    Vector2 pos;
    int amount;
    float timer;
    float maxTimer;
    bool isFinisher;
    bool isCounter;
    bool isHeal = false;
};

struct DashAfterimage {
    Vector2 pos;
    Vector2 aimDir;
    float radius;
    float timer;
    float maxTimer;
};

struct HitSpark {
    Vector2 pos;
    Vector2 vel;
    Color color;
    float size;
    float timer;
    float maxTimer;
};

struct HealthPickup {
    Vector2 pos;
    float radius = 10.0f;
    int healAmount = 18;
    float timer = 0.0f;
    float maxTimer = 10.0f;
};

static const char* ResolveEnemyName(EnemyType type, bool isRanged) {
    if (type == EnemyType::COMMANDER) return "Claw Lord";
    if (isRanged) {
        switch (type) {
            case EnemyType::SKIRMISHER: return "Acid-Spitter";
            case EnemyType::FLANKER:    return "Venom-Flanker";
            case EnemyType::BRUISER:    return "Magma-Mortar";
            default:                    return "Ranged Claw";
        }
    }
    switch (type) {
        case EnemyType::SKIRMISHER: return "Skitter-Claw";
        case EnemyType::FLANKER:    return "Sidestep-Crab";
        case EnemyType::BRUISER:    return "Iron-Shell";
        default:                    return "Claw-Spawn";
    }
}

static PowerUpCard MakePowerUpCard(PowerUpId id) {
    switch (id) {
        case PowerUpId::COUNTER_SURGE:
            return {id, "Counter Surge", "+22% Counter Dmg & +4 HP on Counter", LIME};
        case PowerUpId::TEMPEST_DASH:
            return {id, "Thruster Overdrive", "-14% Dash CD & +12 Dash-Strike Dmg", SKYBLUE};
        case PowerUpId::HEAVY_IMPACT:
            return {id, "Shell-Breaker Core", "+25% Finisher Dmg & Extra Knockback", GOLD};
        case PowerUpId::BLADE_TEMPO:
            return {id, "Arc-Blade Tempo", "+12% Move Speed & +6 Base Dmg", ORANGE};
        case PowerUpId::VITALITY_SURGE:
            return {id, "Aegis Hull Plating", "+25 Max HP, +25% HP Heal & +6% Core Drop", GREEN};
        case PowerUpId::SPARK_VAMPIRISM:
        default:
            return {PowerUpId::SPARK_VAMPIRISM, "Bio-Siphon Matrix", "+1 Heal on Counter/Finisher & +10% Score", VIOLET};
    }
}

static SuperUpgradeCard MakeSuperUpgradeCard(SuperUpgradeId id) {
    switch (id) {
        case SuperUpgradeId::LASER_AXE:
            return {id, "Laser Axe Overhaul", "Wider Cleave Arc, +Reach & +14 Swing Dmg", GOLD};
        case SuperUpgradeId::INFERNO_THRUSTER:
            return {id, "Inferno Ring Thrusters", "Dashing Leaves a Burning Ring of Fire", ORANGE};
        case SuperUpgradeId::DEFENSE_DRONE:
        default:
            return {SuperUpgradeId::DEFENSE_DRONE, "Aegis Striker Drone", "Flying Drone Auto-Fires at Nearest Crab", SKYBLUE};
    }
}

static void RollDraftChoices(PowerUpCard choices[3]) {
    std::vector<PowerUpId> pool;
    for (int i = 0; i < (int)PowerUpId::COUNT; ++i) {
        pool.push_back((PowerUpId)i);
    }

    for (int slot = 0; slot < 3 && !pool.empty(); ++slot) {
        int idx = GetRandomValue(0, (int)pool.size() - 1);
        choices[slot] = MakePowerUpCard(pool[idx]);
        pool.erase(pool.begin() + idx);
    }
}

static void RollSuperChoices(SuperUpgradeCard choices[3]) {
    for (int slot = 0; slot < 3; ++slot) {
        choices[slot] = MakeSuperUpgradeCard((SuperUpgradeId)slot);
    }
}

static std::string FormatBuildSummary(const BuildState& build) {
    std::string summary;

    for (int i = 0; i < (int)SuperUpgradeId::COUNT; ++i) {
        int st = build.superStacks[i];
        if (st > 0) {
            SuperUpgradeCard sc = MakeSuperUpgradeCard((SuperUpgradeId)i);
            if (!summary.empty()) summary += "  |  ";
            summary += "[SUPER CORE] ";
            summary += sc.title;
            if (st > 1) {
                summary += " x" + std::to_string(st);
            }
        }
    }

    for (int i = 0; i < (int)PowerUpId::COUNT; ++i) {
        int st = build.stacks[i];
        if (st > 0) {
            PowerUpCard card = MakePowerUpCard((PowerUpId)i);
            if (!summary.empty()) summary += "  |  ";
            summary += card.title;
            if (st > 1) {
                summary += " x" + std::to_string(st);
            }
        }
    }

    if (summary.empty()) {
        return "Standard Exo-Loadout (No core upgrades drafted yet)";
    }
    return summary;
}

static const char* EnemyStateLabel(EnemyState s) {
    switch (s) {
        case EnemyState::CHASE:    return "CHASE";
        case EnemyState::WINDUP:   return "WINDUP";
        case EnemyState::ATTACK:   return "ATTACK";
        case EnemyState::RECOVERY: return "REC";
        case EnemyState::STAGGER:  return "STAGGER";
        default:                   return "?";
    }
}

static Vector2 ClampToScreen(Vector2 pos, float radius, int screenW, int screenH) {
    pos.x = Clamp(pos.x, radius, (float)screenW - radius);
    pos.y = Clamp(pos.y, radius, (float)screenH - radius);
    return pos;
}

static Vector2 PickPerimeterSpawn(int index, int screenW, int screenH) {
    int side = index % 4;
    float margin = 48.0f;
    if (side == 0) return {margin, GetRandomValue((int)margin, screenH - (int)margin) * 1.0f};
    if (side == 1) return {screenW - margin, GetRandomValue((int)margin, screenH - (int)margin) * 1.0f};
    if (side == 2) return {GetRandomValue((int)margin, screenW - (int)margin) * 1.0f, margin};
    return {GetRandomValue((int)margin, screenW - (int)margin) * 1.0f, screenH - margin};
}

static Enemy MakeEnemy(EnemyType type, Vector2 spawnPos, int wave, bool rangedVariant) {
    Enemy e;
    e.type = type;
    e.isRanged = (type != EnemyType::COMMANDER) && rangedVariant;
    e.name = ResolveEnemyName(type, e.isRanged);
    e.pos = spawnPos;
    e.flankSign = (GetRandomValue(0, 1) == 0) ? -1.0f : 1.0f;
    e.attackCooldown = (float)GetRandomValue(35, 105) / 100.0f;

    float waveHpScale = 1.0f + (wave - 1) * 0.10f;
    float waveSpeedScale = 1.0f + fminf((wave - 1) * 0.01f, 0.12f);

    if (type == EnemyType::SKIRMISHER) {
        e.radius = 16.0f;
        e.maxHp = (int)((e.isRanged ? 34.0f : 38.0f) * waveHpScale);
        e.speed = (e.isRanged ? 98.0f : 114.0f) * waveSpeedScale;
        e.triggerRange = e.isRanged ? 310.0f : 62.0f;
        e.windupDuration = e.isRanged ? 0.62f : 0.56f;
        e.attackDuration = 0.18f;
        e.lungeSpeed = 300.0f;
        e.recoveryDuration = e.isRanged ? 0.85f : 0.60f;
        e.staggerResist = 0.75f;
        e.knockbackResist = 0.90f;
    } else if (type == EnemyType::FLANKER) {
        e.radius = 17.0f;
        e.maxHp = (int)((e.isRanged ? 44.0f : 50.0f) * waveHpScale);
        e.speed = (e.isRanged ? 96.0f : 108.0f) * waveSpeedScale;
        e.triggerRange = e.isRanged ? 340.0f : 70.0f;
        e.windupDuration = e.isRanged ? 0.68f : 0.64f;
        e.attackDuration = 0.20f;
        e.lungeSpeed = 290.0f;
        e.recoveryDuration = e.isRanged ? 0.92f : 0.64f;
        e.staggerResist = 0.70f;
        e.knockbackResist = 0.85f;
    } else if (type == EnemyType::BRUISER) {
        e.radius = 25.0f;
        e.maxHp = (int)((e.isRanged ? 92.0f : 100.0f) * waveHpScale);
        e.speed = (e.isRanged ? 52.0f : 60.0f) * waveSpeedScale;
        e.triggerRange = e.isRanged ? 360.0f : 82.0f;
        e.windupDuration = e.isRanged ? 0.88f : 0.95f;
        e.attackDuration = 0.24f;
        e.lungeSpeed = 235.0f;
        e.recoveryDuration = e.isRanged ? 1.10f : 0.76f;
        e.staggerResist = 0.35f;
        e.knockbackResist = 0.40f;
    } else {
        // Claw Lord (Wave 5, 10, 15... boss)
        float bossScale = 1.0f + ((wave / 5) - 1) * 0.30f;
        if (bossScale < 1.0f) bossScale = 1.0f;
        e.radius = 34.0f;
        e.maxHp = (int)(260.0f * bossScale);
        e.speed = 76.0f * waveSpeedScale;
        e.triggerRange = 104.0f;
        e.windupDuration = 1.05f;
        e.attackDuration = 0.26f;
        e.lungeSpeed = 325.0f;
        e.recoveryDuration = 0.72f;
        e.staggerResist = 0.18f;
        e.knockbackResist = 0.15f;
        e.attackCooldown = 0.45f;
    }

    e.hp = e.maxHp;
    return e;
}

static void SpawnWave(std::vector<Enemy>& enemies, int wave, int screenW, int screenH, SynthAudio& audio) {
    enemies.clear();
    const int maxEnemiesPerWave = 20;
    bool isClawLordWave = (wave > 0 && wave % 5 == 0);
    int rangedChance = (wave <= 1) ? 18 : ((wave < 5) ? (22 + wave * 6) : (34 + (wave - 5) * 4));
    if (rangedChance > 58) rangedChance = 58;

    if (isClawLordWave) {
        audio.Play(audio.bossAlert, 0.95f);
        Vector2 bossPos = {screenW * 0.5f, 54.0f};
        enemies.push_back(MakeEnemy(EnemyType::COMMANDER, bossPos, wave, false));

        int escortCount = 2 + (wave / 5) * 2;
        int maxEscorts = maxEnemiesPerWave - (int)enemies.size();
        if (escortCount > maxEscorts) escortCount = maxEscorts;

        for (int i = 0; i < escortCount; ++i) {
            Vector2 pos = PickPerimeterSpawn(i + 1, screenW, screenH);
            EnemyType escortType = (i == 0) ? EnemyType::BRUISER
                                 : ((i % 2 == 1) ? EnemyType::FLANKER : EnemyType::SKIRMISHER);
            bool makeRanged = (GetRandomValue(0, 99) < rangedChance);
            enemies.push_back(MakeEnemy(escortType, pos, wave, makeRanged));
        }
        return;
    }

    int count = 2 + wave;
    if (count > maxEnemiesPerWave) count = maxEnemiesPerWave;

    for (int i = 0; i < count; ++i) {
        Vector2 pos = PickPerimeterSpawn(i, screenW, screenH);

        EnemyType chosenType = EnemyType::SKIRMISHER;
        int roll = GetRandomValue(0, 99);
        if (wave == 1) {
            chosenType = (i == count - 1 && count >= 3) ? EnemyType::BRUISER
                       : (roll < 55 ? EnemyType::SKIRMISHER : EnemyType::FLANKER);
        } else if (wave == 2) {
            chosenType = (roll < 42) ? EnemyType::SKIRMISHER
                       : (roll < 76 ? EnemyType::FLANKER : EnemyType::BRUISER);
        } else {
            chosenType = (roll < 36) ? EnemyType::SKIRMISHER
                       : (roll < 70 ? EnemyType::FLANKER : EnemyType::BRUISER);
        }

        bool makeRanged = (GetRandomValue(0, 99) < rangedChance);
        enemies.push_back(MakeEnemy(chosenType, pos, wave, makeRanged));
    }
}

static void ApplyHitToEnemy(Enemy& e, int damage, Vector2 hitDir, float baseKnockback, float baseStagger, bool brokeWindup) {
    e.hp -= damage;
    e.hitFlashTimer = 0.075f;
    float finalKnockback = baseKnockback * e.knockbackResist;
    float finalStagger = baseStagger * e.staggerResist;

    if (e.type == EnemyType::COMMANDER && !brokeWindup) {
        e.vel = Vector2Add(e.vel, Vector2Scale(hitDir, finalKnockback * 0.45f));
        return;
    }

    if (e.type == EnemyType::BRUISER && finalStagger < 0.14f && !brokeWindup) {
        e.vel = Vector2Add(e.vel, Vector2Scale(hitDir, finalKnockback * 0.5f));
        return;
    }

    e.vel = Vector2Scale(hitDir, finalKnockback);
    e.state = EnemyState::STAGGER;
    e.stateTimer = finalStagger;
    e.attackCooldown = brokeWindup ? 0.55f : 0.35f;
    e.hasDealtDamage = false;
}

static void SpawnGhost(std::vector<DashAfterimage>& ghosts, Vector2 pos, Vector2 aimDir, float radius) {
    DashAfterimage g;
    g.pos = pos;
    g.aimDir = aimDir;
    g.radius = radius;
    g.timer = 0.0f;
    g.maxTimer = 0.20f;
    ghosts.push_back(g);
}

static void SpawnHitSparks(std::vector<HitSpark>& sparks, Vector2 origin, Vector2 dir, int comboStep, bool brokeWindup) {
    float baseAngle = atan2f(dir.y, dir.x);
    int count = (comboStep == 3) ? 16 : 8;
    if (brokeWindup) count += 12;

    for (int i = 0; i < count; ++i) {
        float spread = brokeWindup ? 1.55f : ((comboStep == 3) ? 1.15f : 0.85f);
        float offsetAngle = ((float)GetRandomValue(-100, 100) / 100.0f) * spread;
        float angle = baseAngle + offsetAngle;
        float speed = (float)GetRandomValue(150, (comboStep == 3 || brokeWindup) ? 460 : 290);

        HitSpark s;
        s.pos = origin;
        s.vel = {cosf(angle) * speed, sinf(angle) * speed};
        s.timer = 0.0f;
        s.maxTimer = (float)GetRandomValue(14, (comboStep == 3 || brokeWindup) ? 32 : 22) / 100.0f;
        s.size = (float)GetRandomValue(3, (comboStep == 3 || brokeWindup) ? 7 : 5);

        if (brokeWindup) {
            int cRoll = i % 3;
            s.color = (cRoll == 0) ? GOLD : ((cRoll == 1) ? LIME : RAYWHITE);
        } else if (comboStep == 3) {
            s.color = (GetRandomValue(0, 1) == 0) ? GOLD : ORANGE;
        } else {
            s.color = (GetRandomValue(0, 2) == 0) ? SKYBLUE : RAYWHITE;
        }

        sparks.push_back(s);
    }
}

static void DrawCrabSilhouette(Vector2 pos, float radius, const Enemy& e, Color bodyColor, Color trimColor, Vector2 aimDir) {
    float angle = atan2f(aimDir.y, aimDir.x);
    float cs = cosf(angle);
    float sn = sinf(angle);

    auto toWorldPos = [&](float lx, float ly) -> Vector2 {
        return {pos.x + lx * cs - ly * sn, pos.y + lx * sn + ly * cs};
    };

    if (e.type == EnemyType::COMMANDER) {
        DrawCircleLines((int)pos.x, (int)pos.y, radius + 5.0f, Fade(GOLD, 0.55f));
    } else if (e.isRanged) {
        DrawCircleLines((int)pos.x, (int)pos.y, radius + 3.0f, Fade(VIOLET, 0.65f));
    }

    DrawCircleV(pos, radius, bodyColor);
    DrawCircleLines((int)pos.x, (int)pos.y, radius, trimColor);

    float clawReach = radius * ((e.type == EnemyType::COMMANDER) ? 1.28f : 1.15f);
    float clawSpread = radius * 0.94f;
    Vector2 leftClaw = toWorldPos(clawReach * 0.68f, -clawSpread);
    Vector2 rightClaw = toWorldPos(clawReach * 0.68f, clawSpread);
    Vector2 leftBase = toWorldPos(radius * 0.35f, -radius * 0.65f);
    Vector2 rightBase = toWorldPos(radius * 0.35f, radius * 0.65f);

    float armThick = (e.type == EnemyType::COMMANDER) ? 6.5f : ((e.type == EnemyType::BRUISER) ? 5.0f : 3.5f);
    DrawLineEx(leftBase, leftClaw, armThick, trimColor);
    DrawLineEx(rightBase, rightClaw, armThick, trimColor);
    DrawCircleV(leftClaw, radius * 0.36f, bodyColor);
    DrawCircleV(rightClaw, radius * 0.36f, bodyColor);
    DrawCircleLines((int)leftClaw.x, (int)leftClaw.y, radius * 0.36f, trimColor);
    DrawCircleLines((int)rightClaw.x, (int)rightClaw.y, radius * 0.36f, trimColor);

    if (e.type == EnemyType::COMMANDER) {
        Vector2 hornTip = toWorldPos(radius * 1.15f, 0.0f);
        Vector2 hornL = toWorldPos(radius * 0.62f, -radius * 0.36f);
        Vector2 hornR = toWorldPos(radius * 0.62f, radius * 0.36f);
        DrawLineEx(hornL, hornTip, 3.5f, GOLD);
        DrawLineEx(hornR, hornTip, 3.5f, GOLD);
    } else if (e.isRanged) {
        Vector2 barrelTip = toWorldPos(radius * 1.22f, 0.0f);
        Vector2 barrelBase = toWorldPos(radius * 0.45f, 0.0f);
        DrawLineEx(barrelBase, barrelTip, 3.5f, VIOLET);
        DrawCircleV(barrelTip, 3.5f, MAGENTA);
    }

    Vector2 eyeL = toWorldPos(radius * 0.55f, -radius * 0.28f);
    Vector2 eyeR = toWorldPos(radius * 0.55f, radius * 0.28f);
    float eyeRSize = (e.type == EnemyType::COMMANDER) ? 3.5f : 2.5f;
    DrawCircleV(eyeL, eyeRSize, e.isRanged ? MAGENTA : YELLOW);
    DrawCircleV(eyeR, eyeRSize, e.isRanged ? MAGENTA : YELLOW);

    if (e.type == EnemyType::BRUISER || e.type == EnemyType::COMMANDER) {
        DrawCircleLines((int)pos.x, (int)pos.y, radius - 4.5f, GOLD);
    }
}

static void DrawExoSuitDefender(Vector2 pos, float radius, Vector2 aimDir,
                                Color armorColor, Color pauldronColor, Color visorColor,
                                bool isDashing, float animTime) {
    float angle = atan2f(aimDir.y, aimDir.x);
    float cs = cosf(angle);
    float sn = sinf(angle);

    auto toWorld = [&](float lx, float ly) -> Vector2 {
        return {pos.x + lx * cs - ly * sn, pos.y + lx * sn + ly * cs};
    };

    float jetScale = isDashing ? 1.55f : (0.75f + 0.20f * sinf(animTime * 24.0f));
    Vector2 jetLBase = toWorld(-radius * 0.85f, -radius * 0.42f);
    Vector2 jetLTip  = toWorld(-radius * (1.20f * jetScale), -radius * 0.42f);
    Vector2 jetRBase = toWorld(-radius * 0.85f, radius * 0.42f);
    Vector2 jetRTip  = toWorld(-radius * (1.20f * jetScale), radius * 0.42f);
    DrawLineEx(jetLBase, jetLTip, isDashing ? 4.5f : 3.0f, ORANGE);
    DrawLineEx(jetRBase, jetRTip, isDashing ? 4.5f : 3.0f, ORANGE);
    DrawLineEx(jetLBase, toWorld(-radius * (1.02f * jetScale), -radius * 0.42f), 2.0f, YELLOW);
    DrawLineEx(jetRBase, toWorld(-radius * (1.02f * jetScale), radius * 0.42f), 2.0f, YELLOW);

    Vector2 packL = toWorld(-radius * 0.62f, -radius * 0.44f);
    Vector2 packR = toWorld(-radius * 0.62f, radius * 0.44f);
    DrawCircleV(packL, radius * 0.24f, Color{42, 52, 74, 255});
    DrawCircleV(packR, radius * 0.24f, Color{42, 52, 74, 255});
    DrawCircleLines((int)packL.x, (int)packL.y, radius * 0.24f, pauldronColor);
    DrawCircleLines((int)packR.x, (int)packR.y, radius * 0.24f, pauldronColor);

    Vector2 chestFront = toWorld(radius * 0.56f, 0.0f);
    Vector2 chestL     = toWorld(-radius * 0.36f, -radius * 0.68f);
    Vector2 chestR     = toWorld(-radius * 0.36f, radius * 0.68f);
    DrawTriangle(chestFront, chestL, chestR, armorColor);
    DrawTriangle(chestFront, chestR, chestL, armorColor);
    DrawLineEx(chestFront, chestL, 2.2f, pauldronColor);
    DrawLineEx(chestFront, chestR, 2.2f, pauldronColor);
    DrawLineEx(chestL, chestR, 2.0f, pauldronColor);

    Vector2 shLFront = toWorld(radius * 0.32f, -radius * 0.62f);
    Vector2 shLOuter = toWorld(-radius * 0.16f, -radius * 1.05f);
    Vector2 shLRear  = toWorld(-radius * 0.56f, -radius * 0.84f);
    DrawTriangle(shLFront, shLOuter, shLRear, pauldronColor);
    DrawTriangle(shLFront, shLRear, shLOuter, pauldronColor);
    DrawLineEx(shLFront, shLOuter, 2.0f, RAYWHITE);
    DrawLineEx(shLOuter, shLRear, 2.0f, RAYWHITE);

    Vector2 shRFront = toWorld(radius * 0.32f, radius * 0.62f);
    Vector2 shROuter = toWorld(-radius * 0.16f, radius * 1.05f);
    Vector2 shRRear  = toWorld(-radius * 0.56f, radius * 0.84f);
    DrawTriangle(shRFront, shRRear, shROuter, pauldronColor);
    DrawTriangle(shRFront, shROuter, shRRear, pauldronColor);
    DrawLineEx(shRFront, shROuter, 2.0f, RAYWHITE);
    DrawLineEx(shROuter, shRRear, 2.0f, RAYWHITE);

    Vector2 armBase = toWorld(radius * 0.24f, radius * 0.78f);
    Vector2 armTip  = toWorld(radius * 1.18f, radius * 0.56f);
    DrawLineEx(armBase, armTip, 4.0f, pauldronColor);
    DrawLineEx(armBase, armTip, 1.8f, RAYWHITE);

    Vector2 helmCenter = toWorld(radius * 0.28f, 0.0f);
    DrawCircleV(helmCenter, radius * 0.42f, armorColor);
    DrawCircleLines((int)helmCenter.x, (int)helmCenter.y, radius * 0.42f, RAYWHITE);

    Vector2 visorTip = toWorld(radius * 0.68f, 0.0f);
    Vector2 visorL   = toWorld(radius * 0.34f, -radius * 0.26f);
    Vector2 visorR   = toWorld(radius * 0.34f, radius * 0.26f);
    DrawTriangle(visorTip, visorL, visorR, visorColor);
    DrawTriangle(visorTip, visorR, visorL, visorColor);
}

static void DrawSweepingSlashArc(Vector2 origin, Vector2 aimDir, float innerR, float outerR,
                                  float halfArcRad, float sweepProgress, bool flipSweep,
                                  Color fillColor, Color edgeColor) {
    float centerAngle = atan2f(aimDir.y, aimDir.x);
    float dirSign = flipSweep ? -1.0f : 1.0f;

    float activeSpan = halfArcRad * Clamp(0.55f + 0.45f * sweepProgress, 0.35f, 1.0f);
    float startA = centerAngle - activeSpan * dirSign;
    float endA = centerAngle + activeSpan * dirSign;
    if (startA > endA) {
        float tmp = startA;
        startA = endA;
        endA = tmp;
    }

    const int segments = 22;
    std::vector<Vector2> outerPts;
    std::vector<Vector2> innerPts;
    outerPts.reserve(segments + 1);
    innerPts.reserve(segments + 1);

    for (int i = 0; i <= segments; ++i) {
        float t = (float)i / (float)segments;
        float a = startA + (endA - startA) * t;
        float tipTaper = 1.0f - 0.32f * powf(fabsf(t - 0.5f) * 2.0f, 1.6f);
        float rOut = innerR + (outerR - innerR) * tipTaper;
        outerPts.push_back({origin.x + cosf(a) * rOut, origin.y + sinf(a) * rOut});
        innerPts.push_back({origin.x + cosf(a) * innerR, origin.y + sinf(a) * innerR});
    }

    for (int i = 0; i < segments; ++i) {
        DrawTriangle(innerPts[i], outerPts[i], outerPts[i + 1], fillColor);
        DrawTriangle(innerPts[i], outerPts[i + 1], innerPts[i + 1], fillColor);
    }

    for (int i = 0; i < segments; ++i) {
        DrawLineEx(outerPts[i], outerPts[i + 1], 3.2f, edgeColor);
    }
}

int main() {
    const int screenW = 1024;
    const int screenH = 640;
    InitWindow(screenW, screenH, "The Abyssal Claw Invasion!");
    SetTargetFPS(60);

    SynthAudio audio;
    audio.Init();

    Vector2 playerPos = {screenW * 0.5f, screenH * 0.5f};
    float playerRadius = 18.0f;
    const float baseMoveSpeed = 250.0f;
    int playerHp = 100;
    int playerMaxHp = 100;
    Vector2 aimDir = {1.0f, 0.0f};
    Vector2 lastMousePos = GetMousePosition();

    bool isDashing = false;
    float dashTimer = 0.0f;
    float dashCooldown = 0.0f;
    float dashStrikeFollowupTimer = 0.0f;
    float afterimageSpawnTimer = 0.0f;
    const float afterimageSpawnInterval = 0.025f;
    Vector2 dashDir = {1.0f, 0.0f};
    const float dashDuration = 0.16f;
    const float dashSpeed = 680.0f;
    const float baseDashCooldownMax = 0.65f;

    bool isDashStrike = false;
    int comboStep = 0;
    float attackTimer = 0.0f;
    float attackMaxTimer = 0.22f;
    float attackCooldown = 0.0f;
    float comboResetTimer = 0.0f;
    float inputBufferTimer = 0.0f;
    const float inputBufferWindow = 0.22f;

    BuildState build;
    bool choosingUpgrade = false;
    bool choosingSuperUpgrade = false;
    bool pendingUpgradeScreen = false;
    float upgradeScreenDelayTimer = 0.0f;
    const float upgradeScreenDelayDuration = 1.0f;

    PowerUpCard draftChoices[3];
    SuperUpgradeCard superChoices[3];
    int countersLanded = 0;
    int bestWave = 1;
    int bestScore = 0;
    bool playedDeathSound = false;
    float animTime = 0.0f;

    float droneOrbitAngle = 0.0f;
    float droneFireTimer = 0.0f;

    int wave = 1;
    int score = 0;
    bool debugOverlay = false;
    float hitStopTimer = 0.0f;
    float screenShakeTimer = 0.0f;
    float screenShakeMag = 0.0f;
    std::vector<Enemy> enemies;
    std::vector<EnemyProjectile> enemyProjectiles;
    std::vector<FireRingZone> fireRings;
    std::vector<DroneBolt> droneBolts;
    std::vector<DamagePopup> popups;
    std::vector<DashAfterimage> afterimages;
    std::vector<HitSpark> sparks;
    std::vector<HealthPickup> pickups;

    SpawnWave(enemies, wave, screenW, screenH, audio);

    auto addPopup = [&](Vector2 pos, int amount, bool isFinisher, bool isCounter, bool isHeal = false) {
        DamagePopup p;
        p.pos = pos;
        p.amount = amount;
        p.timer = 0.0f;
        p.maxTimer = 0.80f;
        p.isFinisher = isFinisher;
        p.isCounter = isCounter;
        p.isHeal = isHeal;
        popups.push_back(p);
    };

    auto advanceToNextWave = [&]() {
        choosingUpgrade = false;
        choosingSuperUpgrade = false;
        pendingUpgradeScreen = false;
        upgradeScreenDelayTimer = 0.0f;
        wave++;
        if (wave > bestWave) bestWave = wave;
        enemyProjectiles.clear();
        fireRings.clear();
        droneBolts.clear();
        SpawnWave(enemies, wave, screenW, screenH, audio);
    };

    auto applyUpgrade = [&](PowerUpId id) {
        audio.Play(audio.upgradeChime, 1.0f);
        build.Add(id);
        int healAmt = 0;

        if (id == PowerUpId::VITALITY_SURGE) {
            playerMaxHp += 25;
            healAmt = (int)fmaxf(1.0f, (float)(playerMaxHp / 4));
            playerHp = (int)fminf((float)playerMaxHp, (float)(playerHp + healAmt));
        } else {
            healAmt = (int)fmaxf(1.0f, (float)(playerMaxHp / 4));
            playerHp = (int)fminf((float)playerMaxHp, (float)(playerHp + healAmt));
        }

        if (healAmt > 0) {
            addPopup({playerPos.x, playerPos.y - 26.0f}, healAmt, false, false, true);
        }
        advanceToNextWave();
    };

    auto applySuperUpgrade = [&](SuperUpgradeId id) {
        audio.Play(audio.upgradeChime, 1.12f);
        build.AddSuper(id);
        int healAmt = (int)fmaxf(1.0f, (float)(playerMaxHp / 4));
        playerHp = (int)fminf((float)playerMaxHp, (float)(playerHp + healAmt));
        if (healAmt > 0) {
            addPopup({playerPos.x, playerPos.y - 26.0f}, healAmt, false, false, true);
        }
        advanceToNextWave();
    };

    auto resetRun = [&]() {
        playerPos = {screenW * 0.5f, screenH * 0.5f};
        playerMaxHp = 100;
        playerHp = playerMaxHp;
        aimDir = {1.0f, 0.0f};
        lastMousePos = GetMousePosition();
        isDashing = false;
        dashTimer = 0.0f;
        dashCooldown = 0.0f;
        dashStrikeFollowupTimer = 0.0f;
        afterimageSpawnTimer = 0.0f;
        isDashStrike = false;
        comboStep = 0;
        attackTimer = 0.0f;
        attackCooldown = 0.0f;
        comboResetTimer = 0.0f;
        inputBufferTimer = 0.0f;
        build.Reset();
        choosingUpgrade = false;
        choosingSuperUpgrade = false;
        pendingUpgradeScreen = false;
        upgradeScreenDelayTimer = 0.0f;
        countersLanded = 0;
        playedDeathSound = false;
        droneOrbitAngle = 0.0f;
        droneFireTimer = 0.0f;
        wave = 1;
        score = 0;
        hitStopTimer = 0.0f;
        screenShakeTimer = 0.0f;
        enemyProjectiles.clear();
        fireRings.clear();
        droneBolts.clear();
        popups.clear();
        afterimages.clear();
        sparks.clear();
        pickups.clear();
        SpawnWave(enemies, wave, screenW, screenH, audio);
    };

    while (!WindowShouldClose()) {
        float dt = GetFrameTime();
        if (dt > 0.05f) dt = 0.05f;
        animTime += dt;

        if (IsKeyPressed(KEY_M)) {
            audio.muted = !audio.muted;
        }
        if (IsKeyPressed(KEY_F3)) {
            debugOverlay = !debugOverlay;
        }

        if (playerHp <= 0) {
            if (!playedDeathSound) {
                audio.Play(audio.gameOverTone, 0.92f);
                playedDeathSound = true;
            }
            if (IsKeyPressed(KEY_R)) {
                resetRun();
            }
        } else if (choosingSuperUpgrade) {
            if (IsKeyPressed(KEY_ONE)) applySuperUpgrade(superChoices[0].id);
            else if (IsKeyPressed(KEY_TWO)) applySuperUpgrade(superChoices[1].id);
            else if (IsKeyPressed(KEY_THREE)) applySuperUpgrade(superChoices[2].id);
        } else if (choosingUpgrade) {
            if (IsKeyPressed(KEY_ONE)) applyUpgrade(draftChoices[0].id);
            else if (IsKeyPressed(KEY_TWO)) applyUpgrade(draftChoices[1].id);
            else if (IsKeyPressed(KEY_THREE)) applyUpgrade(draftChoices[2].id);
        } else if (pendingUpgradeScreen) {
            upgradeScreenDelayTimer -= dt;
            for (int i = 0; i < (int)popups.size(); ++i) {
                popups[i].timer += dt;
                popups[i].pos.y -= 36.0f * dt;
            }
            popups.erase(std::remove_if(popups.begin(), popups.end(),
                                       [](const DamagePopup& p) { return p.timer >= p.maxTimer; }),
                           popups.end());

            for (int i = 0; i < (int)sparks.size(); ++i) {
                sparks[i].timer += dt;
                sparks[i].pos = Vector2Add(sparks[i].pos, Vector2Scale(sparks[i].vel, dt));
                sparks[i].vel = Vector2Scale(sparks[i].vel, powf(0.08f, dt));
            }
            sparks.erase(std::remove_if(sparks.begin(), sparks.end(),
                                       [](const HitSpark& s) { return s.timer >= s.maxTimer; }),
                           sparks.end());

            if (upgradeScreenDelayTimer <= 0.0f) {
                pendingUpgradeScreen = false;
                upgradeScreenDelayTimer = 0.0f;
                if (wave % 5 == 0) {
                    RollSuperChoices(superChoices);
                    choosingSuperUpgrade = true;
                } else {
                    RollDraftChoices(draftChoices);
                    choosingUpgrade = true;
                }
            }
        } else {
            if (screenShakeTimer > 0.0f) {
                screenShakeTimer -= dt;
                if (screenShakeTimer < 0.0f) screenShakeTimer = 0.0f;
            }

            if (hitStopTimer > 0.0f) {
                hitStopTimer -= dt;
                if (hitStopTimer < 0.0f) hitStopTimer = 0.0f;
            } else {
                float moveSpeed = baseMoveSpeed * (1.0f + 0.12f * build.Get(PowerUpId::BLADE_TEMPO));
                float dashCdMax = baseDashCooldownMax * powf(0.86f, (float)build.Get(PowerUpId::TEMPEST_DASH));
                int laserAxeStacks = build.GetSuper(SuperUpgradeId::LASER_AXE);
                int infernoStacks = build.GetSuper(SuperUpgradeId::INFERNO_THRUSTER);
                int droneStacks = build.GetSuper(SuperUpgradeId::DEFENSE_DRONE);

                Vector2 moveInput = {0.0f, 0.0f};
                if (IsKeyDown(KEY_W)) moveInput.y -= 1.0f;
                if (IsKeyDown(KEY_S)) moveInput.y += 1.0f;
                if (IsKeyDown(KEY_A)) moveInput.x -= 1.0f;
                if (IsKeyDown(KEY_D)) moveInput.x += 1.0f;
                bool hasMoveInput = (Vector2LengthSqr(moveInput) > 0.0001f);
                if (hasMoveInput) {
                    moveInput = Vector2Normalize(moveInput);
                }

                Vector2 arrowAim = {0.0f, 0.0f};
                if (IsKeyDown(KEY_UP))    arrowAim.y -= 1.0f;
                if (IsKeyDown(KEY_DOWN))  arrowAim.y += 1.0f;
                if (IsKeyDown(KEY_LEFT))  arrowAim.x -= 1.0f;
                if (IsKeyDown(KEY_RIGHT)) arrowAim.x += 1.0f;
                bool hasArrowAim = (Vector2LengthSqr(arrowAim) > 0.0001f);
                if (hasArrowAim) {
                    arrowAim = Vector2Normalize(arrowAim);
                }

                Vector2 mousePos = GetMousePosition();
                bool mouseMoved = Vector2DistanceSqr(mousePos, lastMousePos) > 2.0f;
                lastMousePos = mousePos;

                if (hasArrowAim) {
                    aimDir = arrowAim;
                } else if (hasMoveInput) {
                    aimDir = moveInput;
                } else if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) || mouseMoved) {
                    Vector2 toMouse = Vector2Subtract(mousePos, playerPos);
                    if (Vector2LengthSqr(toMouse) > 4.0f) {
                        aimDir = Vector2Normalize(toMouse);
                    }
                }

                if (dashCooldown > 0.0f) dashCooldown -= dt;
                if (dashStrikeFollowupTimer > 0.0f) dashStrikeFollowupTimer -= dt;
                if (comboResetTimer > 0.0f) {
                    comboResetTimer -= dt;
                    if (comboResetTimer <= 0.0f) comboStep = 0;
                }
                if (inputBufferTimer > 0.0f) inputBufferTimer -= dt;
                if (attackCooldown > 0.0f) attackCooldown -= dt;

                if (IsKeyPressed(KEY_LEFT_SHIFT) && dashCooldown <= 0.0f && !isDashing) {
                    isDashing = true;
                    dashTimer = dashDuration;
                    dashCooldown = dashCdMax;
                    dashStrikeFollowupTimer = 0.28f;
                    afterimageSpawnTimer = 0.0f;
                    dashDir = hasMoveInput ? moveInput : aimDir;
                    audio.Play(audio.dashWhoosh, 1.0f + 0.05f * (float)build.Get(PowerUpId::TEMPEST_DASH));
                    SpawnGhost(afterimages, playerPos, dashDir, playerRadius);

                    if (infernoStacks > 0) {
                        audio.Play(audio.fireRing, 1.0f);
                        FireRingZone zone;
                        zone.pos = playerPos;
                        zone.radius = 78.0f + (infernoStacks - 1) * 14.0f;
                        zone.tickDamage = 9 + (infernoStacks - 1) * 5;
                        zone.maxTimer = 1.85f + (infernoStacks - 1) * 0.35f;
                        fireRings.push_back(zone);
                    }
                }

                if (isDashing) {
                    dashTimer -= dt;
                    afterimageSpawnTimer -= dt;
                    if (afterimageSpawnTimer <= 0.0f) {
                        afterimageSpawnTimer = afterimageSpawnInterval;
                        SpawnGhost(afterimages, playerPos, dashDir, playerRadius);
                    }
                    playerPos = Vector2Add(playerPos, Vector2Scale(dashDir, dashSpeed * dt));
                    playerPos = ClampToScreen(playerPos, playerRadius, screenW, screenH);
                    if (dashTimer <= 0.0f) {
                        isDashing = false;
                        dashTimer = 0.0f;
                    }
                } else {
                    playerPos = Vector2Add(playerPos, Vector2Scale(moveInput, moveSpeed * dt));
                    playerPos = ClampToScreen(playerPos, playerRadius, screenW, screenH);
                }

                if (IsKeyPressed(KEY_SPACE) || IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                    inputBufferTimer = inputBufferWindow;
                }

                if (inputBufferTimer > 0.0f && attackTimer <= 0.0f && attackCooldown <= 0.0f && !isDashing) {
                    inputBufferTimer = 0.0f;
                    attackTimer = attackMaxTimer;
                    attackCooldown = 0.14f;
                    comboResetTimer = 0.72f;

                    if (dashStrikeFollowupTimer > 0.0f) {
                        isDashStrike = true;
                        dashStrikeFollowupTimer = 0.0f;
                    } else {
                        isDashStrike = false;
                        comboStep = (comboStep % 3) + 1;
                    }

                    if (laserAxeStacks > 0) {
                        audio.Play(audio.axeSwing, isDashStrike ? 1.12f : (0.94f + 0.05f * comboStep));
                    } else {
                        audio.Play(audio.swing, isDashStrike ? 1.18f : (0.96f + 0.06f * comboStep));
                    }

                    if (isDashStrike) {
                        playerPos = Vector2Add(playerPos, Vector2Scale(aimDir, 34.0f));
                        playerPos = ClampToScreen(playerPos, playerRadius, screenW, screenH);
                    } else if (comboStep == 3) {
                        playerPos = Vector2Add(playerPos, Vector2Scale(aimDir, 16.0f));
                        playerPos = ClampToScreen(playerPos, playerRadius, screenW, screenH);
                    }

                    for (int i = 0; i < (int)enemies.size(); ++i) {
                        enemies[i].hitThisSwing = false;
                    }
                }

                if (attackTimer > 0.0f) {
                    float slashReach = isDashStrike ? 98.0f : ((comboStep == 3) ? 92.0f : 78.0f);
                    float minCosAngle = isDashStrike ? 0.18f : ((comboStep == 3) ? -0.15f : 0.05f);
                    if (laserAxeStacks > 0) {
                        slashReach += 22.0f + (laserAxeStacks - 1) * 8.0f;
                        minCosAngle -= 0.22f;
                    }

                    for (int i = 0; i < (int)enemies.size(); ++i) {
                        Enemy& e = enemies[i];
                        if (e.hp <= 0 || e.hitThisSwing) continue;

                        Vector2 toEnemy = Vector2Subtract(e.pos, playerPos);
                        float dist = Vector2Length(toEnemy);
                        if (dist <= slashReach + e.radius) {
                            Vector2 dirToEnemy = (dist > 0.0001f) ? Vector2Scale(toEnemy, 1.0f / dist) : aimDir;
                            if (Vector2DotProduct(aimDir, dirToEnemy) >= minCosAngle) {
                                e.hitThisSwing = true;

                                bool brokeWindup = (e.state == EnemyState::WINDUP && e.type != EnemyType::COMMANDER);
                                bool isFinisher = (!isDashStrike && comboStep == 3);
                                int baseDmg = 18 + 6 * build.Get(PowerUpId::BLADE_TEMPO) + 14 * laserAxeStacks;
                                int dmg = baseDmg;
                                if (isDashStrike) {
                                    dmg = (int)(baseDmg * 1.25f) + 12 * build.Get(PowerUpId::TEMPEST_DASH);
                                } else if (comboStep == 2) {
                                    dmg = (int)(baseDmg * 1.15f);
                                } else if (isFinisher) {
                                    float finMult = 1.55f * (1.0f + 0.25f * build.Get(PowerUpId::HEAVY_IMPACT));
                                    dmg = (int)(baseDmg * finMult);
                                }

                                if (brokeWindup) {
                                    float counterMult = 1.45f * (1.0f + 0.22f * build.Get(PowerUpId::COUNTER_SURGE));
                                    dmg = (int)(dmg * counterMult);
                                    countersLanded++;

                                    int counterHeal = 4 * build.Get(PowerUpId::COUNTER_SURGE) + build.Get(PowerUpId::SPARK_VAMPIRISM);
                                    if (counterHeal > 0) {
                                        playerHp = (int)fminf((float)playerMaxHp, (float)(playerHp + counterHeal));
                                        addPopup({playerPos.x, playerPos.y - 24.0f}, counterHeal, false, false, true);
                                    }
                                } else if (isFinisher) {
                                    int finHeal = build.Get(PowerUpId::SPARK_VAMPIRISM);
                                    if (finHeal > 0) {
                                        playerHp = (int)fminf((float)playerMaxHp, (float)(playerHp + finHeal));
                                        addPopup({playerPos.x, playerPos.y - 24.0f}, finHeal, false, false, true);
                                    }
                                }

                                float kbMult = 1.0f + 0.22f * build.Get(PowerUpId::HEAVY_IMPACT);
                                float knockback = (isFinisher ? 340.0f : (isDashStrike ? 270.0f : 185.0f)) * kbMult;
                                float staggerDur = brokeWindup ? 0.52f : (isFinisher ? 0.34f : 0.20f);
                                ApplyHitToEnemy(e, dmg, dirToEnemy, knockback, staggerDur, brokeWindup);

                                Vector2 sparkPos = Vector2Lerp(playerPos, e.pos, 0.65f);
                                SpawnHitSparks(sparks, sparkPos, dirToEnemy, isDashStrike ? 2 : comboStep, brokeWindup);

                                if (brokeWindup) {
                                    audio.Play(audio.counterChime, 1.05f);
                                    hitStopTimer = 0.065f;
                                    screenShakeTimer = 0.16f;
                                    screenShakeMag = 7.5f;
                                } else if (isFinisher || laserAxeStacks > 0) {
                                    audio.Play(audio.hitHeavy, isFinisher ? 0.95f : 1.05f);
                                    hitStopTimer = isFinisher ? 0.045f : 0.025f;
                                    screenShakeTimer = isFinisher ? 0.12f : 0.07f;
                                    screenShakeMag = isFinisher ? 5.5f : 3.2f;
                                } else {
                                    audio.Play(audio.hitLight, 0.98f + 0.04f * comboStep);
                                    hitStopTimer = 0.016f;
                                    screenShakeTimer = 0.04f;
                                    screenShakeMag = 2.0f;
                                }

                                addPopup({e.pos.x, e.pos.y - e.radius - 6.0f}, dmg, isFinisher, brokeWindup, false);
                            }
                        }
                    }

                    attackTimer -= dt;
                    if (attackTimer <= 0.0f) {
                        attackTimer = 0.0f;
                        isDashStrike = false;
                    }
                }

                if (droneStacks > 0) {
                    droneOrbitAngle += 3.2f * dt;
                    droneFireTimer -= dt;
                    if (droneFireTimer <= 0.0f) {
                        int nearestIdx = -1;
                        float bestDistSq = 420.0f * 420.0f;
                        for (int i = 0; i < (int)enemies.size(); ++i) {
                            if (enemies[i].hp <= 0) continue;
                            float dSq = Vector2DistanceSqr(playerPos, enemies[i].pos);
                            if (dSq < bestDistSq) {
                                bestDistSq = dSq;
                                nearestIdx = i;
                            }
                        }

                        if (nearestIdx >= 0) {
                            Vector2 dronePos = {
                                playerPos.x + cosf(droneOrbitAngle) * 34.0f,
                                playerPos.y + sinf(droneOrbitAngle) * 34.0f
                            };
                            Vector2 toTarget = Vector2Subtract(enemies[nearestIdx].pos, dronePos);
                            float len = Vector2Length(toTarget);
                            if (len > 0.001f) {
                                DroneBolt bolt;
                                bolt.pos = dronePos;
                                bolt.vel = Vector2Scale(toTarget, 540.0f / len);
                                bolt.damage = 16 + (droneStacks - 1) * 8;
                                droneBolts.push_back(bolt);
                                audio.Play(audio.droneBolt, 1.0f + 0.05f * droneStacks);
                                droneFireTimer = fmaxf(0.24f, 0.48f - 0.06f * (droneStacks - 1));
                            }
                        } else {
                            droneFireTimer = 0.12f;
                        }
                    }
                }

                for (int i = 0; i < (int)droneBolts.size(); ++i) {
                    DroneBolt& b = droneBolts[i];
                    b.life -= dt;
                    b.pos = Vector2Add(b.pos, Vector2Scale(b.vel, dt));

                    for (int j = 0; j < (int)enemies.size(); ++j) {
                        Enemy& e = enemies[j];
                        if (e.hp <= 0) continue;
                        float hitR = b.radius + e.radius;
                        if (Vector2DistanceSqr(b.pos, e.pos) <= hitR * hitR) {
                            Vector2 dir = (Vector2LengthSqr(b.vel) > 0.001f) ? Vector2Normalize(b.vel) : aimDir;
                            ApplyHitToEnemy(e, b.damage, dir, 95.0f, 0.10f, false);
                            addPopup({e.pos.x, e.pos.y - e.radius - 6.0f}, b.damage, false, false, false);
                            SpawnHitSparks(sparks, b.pos, dir, 1, false);
                            b.life = 0.0f;
                            break;
                        }
                    }
                }
                droneBolts.erase(std::remove_if(droneBolts.begin(), droneBolts.end(),
                                               [&](const DroneBolt& b) {
                                                   return b.life <= 0.0f || b.pos.x < -20 || b.pos.x > screenW + 20 ||
                                                          b.pos.y < -20 || b.pos.y > screenH + 20;
                                               }),
                               droneBolts.end());

                for (int i = 0; i < (int)fireRings.size(); ++i) {
                    FireRingZone& zone = fireRings[i];
                    zone.timer += dt;
                    zone.tickTimer -= dt;
                    if (zone.tickTimer <= 0.0f) {
                        zone.tickTimer = zone.tickInterval;
                        for (int j = 0; j < (int)enemies.size(); ++j) {
                            Enemy& e = enemies[j];
                            if (e.hp <= 0) continue;
                            float rSum = zone.radius + e.radius;
                            if (Vector2DistanceSqr(zone.pos, e.pos) <= rSum * rSum) {
                                Vector2 away = Vector2Subtract(e.pos, zone.pos);
                                float d = Vector2Length(away);
                                Vector2 dir = (d > 0.001f) ? Vector2Scale(away, 1.0f / d) : aimDir;
                                ApplyHitToEnemy(e, zone.tickDamage, dir, 75.0f, 0.08f, false);
                                addPopup({e.pos.x, e.pos.y - e.radius - 4.0f}, zone.tickDamage, false, false, false);
                            }
                        }
                    }
                }
                fireRings.erase(std::remove_if(fireRings.begin(), fireRings.end(),
                                             [](const FireRingZone& z) { return z.timer >= z.maxTimer; }),
                               fireRings.end());

                for (int i = 0; i < (int)enemies.size(); ++i) {
                    Enemy& e = enemies[i];
                    if (e.hp <= 0) continue;

                    if (e.hitFlashTimer > 0.0f) e.hitFlashTimer -= dt;
                    if (e.attackCooldown > 0.0f) e.attackCooldown -= dt;

                    Vector2 toPlayer = Vector2Subtract(playerPos, e.pos);
                    float dist = Vector2Length(toPlayer);
                    Vector2 dirToPlayer = (dist > 0.0001f) ? Vector2Scale(toPlayer, 1.0f / dist) : Vector2{1.0f, 0.0f};

                    if (e.state == EnemyState::CHASE) {
                        e.attackDir = dirToPlayer;
                        Vector2 moveDir = dirToPlayer;
                        if (e.type == EnemyType::FLANKER) {
                            Vector2 perp = {-dirToPlayer.y * e.flankSign, dirToPlayer.x * e.flankSign};
                            float blend = (dist < 150.0f) ? 0.72f : 0.35f;
                            moveDir = Vector2Normalize(Vector2Add(Vector2Scale(dirToPlayer, 1.0f - blend),
                                                                  Vector2Scale(perp, blend)));
                        }

                        e.vel = Vector2Add(e.vel, Vector2Scale(moveDir, e.speed * 7.5f * dt));
                        float maxSpd = e.speed * 1.25f;
                        if (Vector2Length(e.vel) > maxSpd) {
                            e.vel = Vector2Scale(Vector2Normalize(e.vel), maxSpd);
                        }
                        e.pos = Vector2Add(e.pos, Vector2Scale(e.vel, dt));
                        e.vel = Vector2Scale(e.vel, powf(0.015f, dt));

                        if (dist <= e.triggerRange && e.attackCooldown <= 0.0f) {
                            e.state = EnemyState::WINDUP;
                            e.stateTimer = e.windupDuration;
                            e.attackDir = dirToPlayer;
                            e.hasDealtDamage = false;
                            e.vel = {0.0f, 0.0f};
                        }
                    } else if (e.state == EnemyState::WINDUP) {
                        e.stateTimer -= dt;
                        e.attackDir = dirToPlayer;
                        e.vel = Vector2Scale(e.vel, powf(0.001f, dt));
                        if (e.stateTimer <= 0.0f) {
                            e.state = EnemyState::ATTACK;
                            e.stateTimer = e.attackDuration;
                            e.hasDealtDamage = false;
                            if (!e.isRanged) {
                                e.vel = Vector2Scale(e.attackDir, e.lungeSpeed);
                            } else {
                                e.vel = {0.0f, 0.0f};
                            }
                        }
                    } else if (e.state == EnemyState::ATTACK) {
                        e.stateTimer -= dt;
                        if (!e.isRanged) {
                            e.pos = Vector2Add(e.pos, Vector2Scale(e.vel, dt));
                        } else if (!e.hasDealtDamage) {
                            e.hasDealtDamage = true;
                            EnemyProjectile proj;
                            proj.pos = Vector2Add(e.pos, Vector2Scale(e.attackDir, e.radius + 6.0f));
                            float projSpeed = (e.type == EnemyType::BRUISER) ? 255.0f : 310.0f;
                            proj.vel = Vector2Scale(e.attackDir, projSpeed);
                            proj.radius = (e.type == EnemyType::BRUISER) ? 9.0f : 6.0f;
                            proj.damage = (e.type == EnemyType::BRUISER) ? 16 : 11;
                            proj.color = (e.type == EnemyType::BRUISER) ? GOLD : LIME;
                            enemyProjectiles.push_back(proj);
                        }

                        if (!e.isRanged && !e.hasDealtDamage && !isDashing) {
                            float hitRadius = playerRadius + e.radius + 6.0f;
                            if (Vector2DistanceSqr(playerPos, e.pos) <= hitRadius * hitRadius) {
                                e.hasDealtDamage = true;
                                int dmg = (e.type == EnemyType::COMMANDER) ? 18
                                        : ((e.type == EnemyType::BRUISER) ? 15 : 10);
                                playerHp -= dmg;
                                screenShakeTimer = 0.14f;
                                screenShakeMag = 6.0f;
                                addPopup({playerPos.x, playerPos.y - 24.0f}, dmg, false, false, false);
                            }
                        }

                        if (e.stateTimer <= 0.0f) {
                            e.state = EnemyState::RECOVERY;
                            e.stateTimer = e.recoveryDuration;
                            e.vel = {0.0f, 0.0f};
                        }
                    } else if (e.state == EnemyState::RECOVERY) {
                        e.stateTimer -= dt;
                        e.vel = Vector2Scale(e.vel, powf(0.005f, dt));
                        if (e.stateTimer <= 0.0f) {
                            e.state = EnemyState::CHASE;
                            e.attackCooldown = (e.type == EnemyType::COMMANDER) ? 0.42f : 0.55f;
                        }
                    } else if (e.state == EnemyState::STAGGER) {
                        e.stateTimer -= dt;
                        e.pos = Vector2Add(e.pos, Vector2Scale(e.vel, dt));
                        e.vel = Vector2Scale(e.vel, powf(0.003f, dt));
                        if (e.stateTimer <= 0.0f) {
                            e.state = EnemyState::CHASE;
                        }
                    }

                    e.pos = ClampToScreen(e.pos, e.radius, screenW, screenH);
                }

                for (int i = 0; i < (int)enemies.size(); ++i) {
                    if (enemies[i].hp <= 0) continue;
                    for (int j = i + 1; j < (int)enemies.size(); ++j) {
                        if (enemies[j].hp <= 0) continue;
                        Vector2 delta = Vector2Subtract(enemies[j].pos, enemies[i].pos);
                        float dist = Vector2Length(delta);
                        float minDist = enemies[i].radius + enemies[j].radius;
                        if (dist > 0.0001f && dist < minDist) {
                            float overlap = (minDist - dist) * 0.5f;
                            Vector2 normal = Vector2Scale(delta, 1.0f / dist);
                            enemies[i].pos = Vector2Subtract(enemies[i].pos, Vector2Scale(normal, overlap));
                            enemies[j].pos = Vector2Add(enemies[j].pos, Vector2Scale(normal, overlap));
                            enemies[i].pos = ClampToScreen(enemies[i].pos, enemies[i].radius, screenW, screenH);
                            enemies[j].pos = ClampToScreen(enemies[j].pos, enemies[j].radius, screenW, screenH);
                        }
                    }
                }

                for (int i = 0; i < (int)enemyProjectiles.size(); ++i) {
                    EnemyProjectile& p = enemyProjectiles[i];
                    p.life -= dt;
                    p.pos = Vector2Add(p.pos, Vector2Scale(p.vel, dt));

                    if (!isDashing) {
                        float hitR = playerRadius + p.radius;
                        if (Vector2DistanceSqr(playerPos, p.pos) <= hitR * hitR) {
                            playerHp -= p.damage;
                            screenShakeTimer = 0.12f;
                            screenShakeMag = 5.0f;
                            addPopup({playerPos.x, playerPos.y - 24.0f}, p.damage, false, false, false);
                            p.life = 0.0f;
                        }
                    }
                }
                enemyProjectiles.erase(std::remove_if(enemyProjectiles.begin(), enemyProjectiles.end(),
                                                     [&](const EnemyProjectile& p) {
                                                         return p.life <= 0.0f || p.pos.x < -30 || p.pos.x > screenW + 30 ||
                                                                p.pos.y < -30 || p.pos.y > screenH + 30;
                                                     }),
                                     enemyProjectiles.end());

                for (int i = 0; i < (int)enemies.size(); ++i) {
                    if (enemies[i].hp <= 0) {
                        int basePts = (enemies[i].type == EnemyType::COMMANDER) ? 350
                                    : ((enemies[i].type == EnemyType::BRUISER) ? 140 : 80);
                        float scoreMult = 1.0f + 0.10f * build.Get(PowerUpId::SPARK_VAMPIRISM);
                        int gained = (int)(basePts * scoreMult);
                        score += gained;
                        if (score > bestScore) bestScore = score;

                        int dropChance = 22 + 6 * build.Get(PowerUpId::VITALITY_SURGE);
                        if (GetRandomValue(0, 99) < dropChance) {
                            HealthPickup hpDrop;
                            hpDrop.pos = enemies[i].pos;
                            hpDrop.healAmount = 16 + 4 * build.Get(PowerUpId::VITALITY_SURGE);
                            pickups.push_back(hpDrop);
                        }
                    }
                }
                enemies.erase(std::remove_if(enemies.begin(), enemies.end(),
                                             [](const Enemy& e) { return e.hp <= 0; }),
                              enemies.end());

                for (int i = 0; i < (int)pickups.size(); ++i) {
                    HealthPickup& pk = pickups[i];
                    pk.timer += dt;
                    float rSum = playerRadius + pk.radius + 6.0f;
                    if (Vector2DistanceSqr(playerPos, pk.pos) <= rSum * rSum) {
                        int healed = (int)fminf((float)(playerMaxHp - playerHp), (float)pk.healAmount);
                        if (healed > 0) {
                            playerHp += healed;
                            addPopup({playerPos.x, playerPos.y - 24.0f}, healed, false, false, true);
                        }
                        audio.Play(audio.healPickup, 1.0f);
                        pk.timer = pk.maxTimer;
                    }
                }
                pickups.erase(std::remove_if(pickups.begin(), pickups.end(),
                                             [](const HealthPickup& pk) { return pk.timer >= pk.maxTimer; }),
                              pickups.end());

                for (int i = 0; i < (int)popups.size(); ++i) {
                    popups[i].timer += dt;
                    popups[i].pos.y -= 36.0f * dt;
                }
                popups.erase(std::remove_if(popups.begin(), popups.end(),
                                           [](const DamagePopup& p) { return p.timer >= p.maxTimer; }),
                             popups.end());

                for (int i = 0; i < (int)afterimages.size(); ++i) {
                    afterimages[i].timer += dt;
                }
                afterimages.erase(std::remove_if(afterimages.begin(), afterimages.end(),
                                                 [](const DashAfterimage& g) { return g.timer >= g.maxTimer; }),
                                  afterimages.end());

                for (int i = 0; i < (int)sparks.size(); ++i) {
                    sparks[i].timer += dt;
                    sparks[i].pos = Vector2Add(sparks[i].pos, Vector2Scale(sparks[i].vel, dt));
                    sparks[i].vel = Vector2Scale(sparks[i].vel, powf(0.08f, dt));
                }
                sparks.erase(std::remove_if(sparks.begin(), sparks.end(),
                                           [](const HitSpark& s) { return s.timer >= s.maxTimer; }),
                             sparks.end());

                if (enemies.empty() && !pendingUpgradeScreen && !choosingUpgrade && !choosingSuperUpgrade && playerHp > 0) {
                    pendingUpgradeScreen = true;
                    upgradeScreenDelayTimer = upgradeScreenDelayDuration;
                }
            }
        }

        Vector2 shakeOffset = {0.0f, 0.0f};
        if (screenShakeTimer > 0.0f) {
            shakeOffset.x = (float)GetRandomValue(-100, 100) / 100.0f * screenShakeMag;
            shakeOffset.y = (float)GetRandomValue(-100, 100) / 100.0f * screenShakeMag;
        }

        BeginDrawing();
        ClearBackground(Color{16, 20, 30, 255});

        const int gridStep = 64;
        for (int gx = 0; gx <= screenW; gx += gridStep) {
            DrawLine(gx, 0, gx, screenH, Color{24, 30, 44, 255});
        }
        for (int gy = 0; gy <= screenH; gy += gridStep) {
            DrawLine(0, gy, screenW, gy, Color{24, 30, 44, 255});
        }

        for (int i = 0; i < (int)fireRings.size(); ++i) {
            const FireRingZone& z = fireRings[i];
            float alpha = Clamp(1.0f - (z.timer / z.maxTimer), 0.15f, 0.85f);
            Vector2 c = Vector2Add(z.pos, shakeOffset);
            DrawCircleV(c, z.radius, Fade(ORANGE, 0.16f * alpha));
            DrawCircleLines((int)c.x, (int)c.y, z.radius, Fade(ORANGE, 0.85f * alpha));
            DrawCircleLines((int)c.x, (int)c.y, z.radius * 0.65f, Fade(YELLOW, 0.55f * alpha));
        }

        for (int i = 0; i < (int)pickups.size(); ++i) {
            const HealthPickup& pk = pickups[i];
            float blink = (pk.timer > pk.maxTimer - 2.0f) ? (0.45f + 0.55f * sinf(animTime * 20.0f)) : 1.0f;
            Vector2 p = Vector2Add(pk.pos, shakeOffset);
            DrawCircleV(p, pk.radius, Fade(GREEN, 0.85f * blink));
            DrawCircleLines((int)p.x, (int)p.y, pk.radius, Fade(LIME, blink));
            DrawRectangle((int)p.x - 2, (int)p.y - 6, 4, 12, Fade(RAYWHITE, blink));
            DrawRectangle((int)p.x - 6, (int)p.y - 2, 12, 4, Fade(RAYWHITE, blink));
        }

        for (int i = 0; i < (int)afterimages.size(); ++i) {
            const DashAfterimage& g = afterimages[i];
            float alpha = 0.45f * (1.0f - g.timer / g.maxTimer);
            Vector2 gp = Vector2Add(g.pos, shakeOffset);
            DrawExoSuitDefender(gp, g.radius, g.aimDir,
                                Fade(SKYBLUE, alpha), Fade(GOLD, alpha * 0.85f), Fade(RAYWHITE, alpha),
                                true, animTime);
        }

        if (attackTimer > 0.0f) {
            int laserAxeStacks = build.GetSuper(SuperUpgradeId::LASER_AXE);
            float reach = isDashStrike ? 98.0f : ((comboStep == 3) ? 92.0f : 78.0f);
            float innerR = playerRadius + 4.0f;
            float halfArc = isDashStrike ? 0.85f : ((comboStep == 3) ? 1.15f : 0.95f);
            if (laserAxeStacks > 0) {
                reach += 22.0f + (laserAxeStacks - 1) * 8.0f;
                halfArc += 0.30f;
            }
            float progress = 1.0f - (attackTimer / attackMaxTimer);
            bool flip = false;
            Color fillCol = (laserAxeStacks > 0) ? Fade(GOLD, 0.32f)
                          : (isDashStrike ? Fade(SKYBLUE, 0.30f)
                          : ((comboStep == 3) ? Fade(GOLD, 0.32f) : Fade(RAYWHITE, 0.22f)));
            Color edgeCol = (laserAxeStacks > 0) ? GOLD
                          : (isDashStrike ? SKYBLUE
                          : ((comboStep == 3) ? GOLD : RAYWHITE));
            DrawSweepingSlashArc(Vector2Add(playerPos, shakeOffset), aimDir, innerR, reach + 10.0f,
                                 halfArc, progress, flip, fillCol, edgeCol);
        }

        if (build.GetSuper(SuperUpgradeId::DEFENSE_DRONE) > 0) {
            Vector2 dronePos = {
                playerPos.x + cosf(droneOrbitAngle) * 34.0f + shakeOffset.x,
                playerPos.y + sinf(droneOrbitAngle) * 34.0f + shakeOffset.y
            };
            DrawCircleV(dronePos, 7.5f, SKYBLUE);
            DrawCircleLines((int)dronePos.x, (int)dronePos.y, 7.5f, RAYWHITE);
        }

        Vector2 pDraw = Vector2Add(playerPos, shakeOffset);
        Color armorCol = isDashing ? SKYBLUE : Color{62, 148, 224, 255};
        Color pauldronCol = isDashing ? RAYWHITE : Color{226, 178, 56, 255};
        Color visorCol = (dashStrikeFollowupTimer > 0.0f) ? GOLD : Color{110, 245, 255, 255};
        DrawExoSuitDefender(pDraw, playerRadius, aimDir, armorCol, pauldronCol, visorCol, isDashing, animTime);

        if (dashStrikeFollowupTimer > 0.0f) {
            DrawCircleLines((int)pDraw.x, (int)pDraw.y, playerRadius + 5.0f, GOLD);
        }

        for (int i = 0; i < (int)enemies.size(); ++i) {
            const Enemy& e = enemies[i];
            Vector2 ePos = Vector2Add(e.pos, shakeOffset);

            if (e.state == EnemyState::WINDUP) {
                bool uncounterable = (e.type == EnemyType::COMMANDER);
                Color teleColor = uncounterable ? MAGENTA : RED;
                float progress = Clamp(1.0f - (e.stateTimer / fmaxf(0.01f, e.windupDuration)), 0.0f, 1.0f);
                float ringR = e.radius + 10.0f + (1.0f - progress) * 14.0f;
                DrawCircleLines((int)ePos.x, (int)ePos.y, ringR, teleColor);

                if (uncounterable) {
                    DrawText("NO COUNTER", (int)(ePos.x - 36.0f), (int)(ePos.y - e.radius - 30.0f), 12, MAGENTA);
                }

                if (e.isRanged) {
                    Vector2 aimEnd = Vector2Add(ePos, Vector2Scale(e.attackDir, e.triggerRange));
                    DrawLineEx(ePos, aimEnd, 1.6f, Fade(teleColor, 0.55f));
                } else {
                    Vector2 lungeEnd = Vector2Add(ePos, Vector2Scale(e.attackDir, e.radius + 26.0f));
                    DrawLineEx(ePos, lungeEnd, 2.5f, teleColor);
                }
            }

            Color bodyCol = (e.hitFlashTimer > 0.0f) ? RAYWHITE
                          : ((e.state == EnemyState::WINDUP) ? Color{220, 75, 55, 255}
                          : ((e.state == EnemyState::STAGGER) ? Color{130, 145, 175, 255}
                          : ((e.type == EnemyType::COMMANDER) ? Color{145, 32, 48, 255}
                          : ((e.type == EnemyType::BRUISER) ? Color{138, 66, 42, 255}
                          : ((e.type == EnemyType::FLANKER) ? Color{178, 92, 42, 255}
                          : Color{196, 56, 56, 255})))));
            Color trimCol = (e.state == EnemyState::WINDUP) ? YELLOW
                          : ((e.type == EnemyType::COMMANDER) ? GOLD
                          : (e.isRanged ? VIOLET : RAYWHITE));

            DrawCrabSilhouette(ePos, e.radius, e, bodyCol, trimCol, e.attackDir);

            float barW = (e.type == EnemyType::COMMANDER) ? 68.0f : (e.radius * 2.0f);
            float barH = (e.type == EnemyType::COMMANDER) ? 7.0f : 5.0f;
            float hpPct = Clamp((float)e.hp / (float)fmax(1, e.maxHp), 0.0f, 1.0f);
            int bx = (int)(ePos.x - barW * 0.5f);
            int by = (int)(ePos.y - e.radius - ((e.type == EnemyType::COMMANDER) ? 18.0f : 13.0f));
            DrawRectangle(bx, by, (int)barW, (int)barH, Color{35, 12, 16, 255});
            DrawRectangle(bx, by, (int)(barW * hpPct), (int)barH,
                          (e.type == EnemyType::COMMANDER) ? GOLD : RED);

            if (e.type == EnemyType::COMMANDER) {
                DrawText("CLAW LORD", bx, by - 14, 12, GOLD);
            }

            if (debugOverlay) {
                DrawText(TextFormat("%s %.2f", EnemyStateLabel(e.state), e.stateTimer),
                         (int)(ePos.x - 28.0f), (int)(ePos.y + e.radius + 4.0f), 11, YELLOW);
            }
        }

        for (int i = 0; i < (int)enemyProjectiles.size(); ++i) {
            const EnemyProjectile& p = enemyProjectiles[i];
            Vector2 pp = Vector2Add(p.pos, shakeOffset);
            DrawCircleV(pp, p.radius, p.color);
            DrawCircleLines((int)pp.x, (int)pp.y, p.radius, RAYWHITE);
        }

        for (int i = 0; i < (int)droneBolts.size(); ++i) {
            const DroneBolt& b = droneBolts[i];
            Vector2 bp = Vector2Add(b.pos, shakeOffset);
            DrawCircleV(bp, b.radius, SKYBLUE);
            DrawCircleV(bp, b.radius * 0.5f, RAYWHITE);
        }

        for (int i = 0; i < (int)sparks.size(); ++i) {
            const HitSpark& s = sparks[i];
            float alpha = Clamp(1.0f - (s.timer / s.maxTimer), 0.0f, 1.0f);
            Vector2 sp = Vector2Add(s.pos, shakeOffset);
            DrawCircleV(sp, s.size * alpha, Fade(s.color, alpha));
        }

        for (int i = 0; i < (int)popups.size(); ++i) {
            const DamagePopup& p = popups[i];
            float alpha = Clamp(1.0f - (p.timer / p.maxTimer), 0.0f, 1.0f);
            Color col = p.isHeal ? Fade(LIME, alpha)
                      : (p.isCounter ? Fade(LIME, alpha)
                      : (p.isFinisher ? Fade(GOLD, alpha) : Fade(RAYWHITE, alpha)));
            int fontSize = (p.isCounter || p.isFinisher) ? 22 : 17;
            const char* txt = p.isHeal ? TextFormat("+%d", p.amount)
                            : (p.isCounter ? TextFormat("COUNTER %d!", p.amount)
                            : TextFormat("%d", p.amount));
            DrawText(txt, (int)p.pos.x, (int)p.pos.y, fontSize, col);
        }

        DrawRectangle(16, 14, 224, 16, Color{30, 36, 52, 255});
        float pHpPct = Clamp((float)playerHp / (float)fmax(1, playerMaxHp), 0.0f, 1.0f);
        DrawRectangle(16, 14, (int)(224.0f * pHpPct), 16, GREEN);
        DrawRectangleLines(16, 14, 224, 16, RAYWHITE);
        DrawText(TextFormat("HP: %d / %d", playerHp, playerMaxHp), 22, 16, 12, BLACK);

        float dashCdMax = baseDashCooldownMax * powf(0.86f, (float)build.Get(PowerUpId::TEMPEST_DASH));
        float dashReadyPct = Clamp(1.0f - (dashCooldown / fmaxf(0.01f, dashCdMax)), 0.0f, 1.0f);
        DrawRectangle(16, 35, 140, 8, Color{25, 30, 44, 255});
        DrawRectangle(16, 35, (int)(140.0f * dashReadyPct), 8,
                      (dashCooldown <= 0.0f) ? SKYBLUE : DARKBLUE);

        DrawText(TextFormat("Wave: %d   Score: %d   Counters: %d", wave, score, countersLanded),
                 16, 48, 18, RAYWHITE);
        DrawText(TextFormat("Best Wave: %d   Best Score: %d   [M] Mute: %s",
                            bestWave, bestScore, audio.muted ? "ON" : "OFF"),
                 16, 70, 14, LIGHTGRAY);
        DrawText(TextFormat("WASD Move | Arrows Aim | Space / Click Attack | Shift Dash | %s",
                            FormatBuildSummary(build).c_str()),
                 16, screenH - 26, 14, SKYBLUE);

        if (pendingUpgradeScreen) {
            const char* banner = (wave % 5 == 0)
                ? "WAVE CLEARED! SUPER CORE UPGRADE INCOMING..."
                : "WAVE CLEARED! CORE UPGRADE INCOMING...";
            int bw = MeasureText(banner, 24);
            DrawRectangle((screenW - bw) / 2 - 18, 108, bw + 36, 40, Fade(BLACK, 0.75f));
            DrawText(banner, (screenW - bw) / 2, 116, 24, GOLD);
        }

        if (choosingUpgrade) {
            DrawRectangle(0, 0, screenW, screenH, Fade(BLACK, 0.68f));
            const char* header = "WAVE CLEARED - CHOOSE A CORE UPGRADE [1] [2] [3]";
            int hw = MeasureText(header, 26);
            DrawText(header, (screenW - hw) / 2, 125, 26, GOLD);

            int cardW = 280;
            int cardH = 185;
            int gap = 28;
            int totalW = cardW * 3 + gap * 2;
            int startX = (screenW - totalW) / 2;
            int cardY = 205;

            for (int i = 0; i < 3; ++i) {
                int cx = startX + i * (cardW + gap);
                DrawRectangle(cx, cardY, cardW, cardH, Color{26, 33, 48, 255});
                DrawRectangleLines(cx, cardY, cardW, cardH, draftChoices[i].accent);
                DrawText(TextFormat("[%d] %s", i + 1, draftChoices[i].title), cx + 16, cardY + 20, 20, draftChoices[i].accent);
                DrawText(draftChoices[i].statLine, cx + 16, cardY + 62, 15, RAYWHITE);
                DrawText(TextFormat("Current Stacks: %d", build.Get(draftChoices[i].id)), cx + 16, cardY + 105, 15, LIGHTGRAY);
                DrawText("+25% Max HP Heal on Pick", cx + 16, cardY + 142, 14, LIME);
            }
        }

        if (choosingSuperUpgrade) {
            DrawRectangle(0, 0, screenW, screenH, Fade(BLACK, 0.76f));
            const char* header = "CLAW LORD DEFEATED - CHOOSE A SUPER CORE UPGRADE [1] [2] [3]";
            int hw = MeasureText(header, 24);
            DrawText(header, (screenW - hw) / 2, 120, 24, GOLD);

            int cardW = 286;
            int cardH = 195;
            int gap = 24;
            int totalW = cardW * 3 + gap * 2;
            int startX = (screenW - totalW) / 2;
            int cardY = 200;

            for (int i = 0; i < 3; ++i) {
                int cx = startX + i * (cardW + gap);
                DrawRectangle(cx, cardY, cardW, cardH, Color{34, 24, 46, 255});
                DrawRectangleLines(cx, cardY, cardW, cardH, superChoices[i].accent);
                DrawText(TextFormat("[%d] %s", i + 1, superChoices[i].title), cx + 16, cardY + 18, 19, superChoices[i].accent);
                DrawText(superChoices[i].statLine, cx + 16, cardY + 58, 15, RAYWHITE);
                DrawText(TextFormat("Super Core Stacks: %d", build.GetSuper(superChoices[i].id)), cx + 16, cardY + 102, 15, LIGHTGRAY);
                DrawText("+25% Max HP Heal on Pick", cx + 16, cardY + 148, 14, LIME);
            }
        }

        if (playerHp <= 0) {
            DrawRectangle(0, 0, screenW, screenH, Fade(BLACK, 0.72f));
            const char* go = "EXO-SUIT OFFLINE - PRESS [R] TO REDEPLOY";
            DrawText(go, (screenW - MeasureText(go, 28)) / 2, screenH / 2 - 24, 28, RED);
            DrawText(TextFormat("Reached Wave %d | Score %d | Best Wave %d", wave, score, bestWave),
                     (screenW - 420) / 2, screenH / 2 + 16, 20, RAYWHITE);
        }

        EndDrawing();
    }

    audio.Shutdown();
    CloseWindow();
    return 0;
}
