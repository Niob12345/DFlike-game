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
#include <vector>

namespace hist { class WorldMap; }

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

    // Generate a BRAND-NEW world from settings (HTML-parity terrain knobs), then
    // simulate `years` of history. `settings` keys: seed(String), size(String
    // small|medium|large) OR w/h(int), wrap, continents, minAlt, maxAlt,
    // seaLevel, coastline, oceanDepth, tectonics, mountains, volcanism, erosion,
    // peaks, volcanoes, islands, archipelago, coastIslets, temperature, humidity,
    // rivers, lakes, magic, alignment, years, director.
    Dictionary generate_world(const Dictionary &settings);

    // Serialized .world bytes of the last generated/loaded world (for saving a
    // generated world to disk). Empty if no world yet.
    PackedByteArray world_bytes() const;

    // HOOK для будущего генератора ЛОКАЛЬНОЙ карты: вся информация гекса глобальной
    // карты (биом/высота/климат/река/ресурсы/фауна/владелец/племя) по (x,y).
    Dictionary hex_info(int x, int y) const;

    // ЛОКАЛЬНАЯ гексагональная карта одного глобального гекса (сцена «высадки»),
    // детерминированно выведенная из всей информации гекса. Возвращает плоскую
    // сетку size×size: материалы (mat), высоту поверхности (z, 0..255 — задел под
    // будущие РАСКОПКИ/3D), метку ресурса (res). Пока только плоскость.
    Dictionary local_map(int x, int y, int size) const;

    String engine_version() const;

private:
    // Общее ядро: симулировать историю на готовой карте и упаковать результат.
    Dictionary simulate_and_pack(hist::WorldMap &m, int seed, int years, bool use_director);

    // Снимок последнего сгенерированного мира — чтобы hex_info() отдавал данные
    // уже после generate(). Владеет копией карты + финальным слоем владения.
    hist::WorldMap *m_map = nullptr;
    std::vector<int> m_owner;
    int m_w = 0, m_h = 0, m_years = 0, m_seed = 0;

    // Снимок городов (для hex_info после симуляции): движок к тому моменту удалён.
    struct CitySnap { int hex; int founded; int razed; bool capital; bool province;
                      std::string name; std::string state; };
    std::vector<CitySnap> m_cities;
};

} // namespace godot
