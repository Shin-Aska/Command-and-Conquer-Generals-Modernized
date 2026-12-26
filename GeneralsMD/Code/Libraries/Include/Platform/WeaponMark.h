#pragma once

// A visible terrain contact, including the shallow bed in Modern water.
// The serialized values are independent of weapon template IDs, which can
// change when the player switches mods.
struct WeaponMark {
    enum Kind : unsigned char { Scud, Beta, Gamma, Demolition, Beam, Heavy, Heat };
    float x=0, y=0, radius=0;
    Kind kind=Scud;
    unsigned owner=0; // Live toxin field or beam remnant. Zero on an interpolated cut.
    int tick=0;
    unsigned launcher=0; // Only the latest visible pulse can extend a sweep.
    static constexpr unsigned MaxMarks=262144;
};
