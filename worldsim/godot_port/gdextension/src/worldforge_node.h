#pragma once
// =====================================================================
//  Worldforge — GDExtension binding (demo build).
//  generate(map_path, seed, years, use_director) runs the deterministic
//  C++ engine and returns a Godot Dictionary with: meta, eras, threats,
//  legends, faiths, the MAP section (terrain/realmColors/cities/frames/
//  routes/tribes — same data as chronicle.json) and STATES (each with its
//  rulers) so the demo can draw countries per year and act as an
//  encyclopedia with clickable states/rulers. One seed -> the same world.
// =====================================================================
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/string.hpp>

namespace godot {

class Worldforge : public RefCounted {
    GDCLASS(Worldforge, RefCounted);

protected:
    static void _bind_methods();

public:
    Worldforge();
    ~Worldforge();

    // Full simulation -> chronicle Dictionary (incl. map + states + rulers).
    Dictionary generate(const String &map_path, int seed, int years, bool use_director);

    String engine_version() const;
};

} // namespace godot
