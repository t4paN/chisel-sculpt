#pragma once
#include "part_source.h"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// The parts Insert places: the built-in kits, made in code, and the user's, .chisel files in kits/ beside
// settings.cfg with every mesh in one a part. Placing takes the part's own mesh along (part_source.h), so a project
// opens the same with the kit gone.

struct KitPart {
    std::string name;
    std::shared_ptr<PartSource> src;
    bool cut  = false;         // a cutter: placed as Cut unless Ctrl turns it round
    bool half = false;         // sits halfway in, not on its underside (a ball)
    std::vector<uint8_t> icon; // kIcon x kIcon brightness, 0 = nothing there
    static constexpr int kIcon = 48;
};

struct Kit {
    std::string name;
    std::string file;          // empty = built in
    int first = 0, count = 0;  // in KitLibrary::parts
};

class KitLibrary {
public:
    std::vector<Kit>     kits;
    std::vector<KitPart> parts;     // every kit's, in order: InputState::insert_part is an index in here

    // Looks at the kits folder again if anything in it changed. `uv_ball`: which sphere "Sphere" is.
    void refresh(bool uv_ball);
    const KitPart& part(int i) const { return parts[i < 0 || i >= (int)parts.size() ? 0 : i]; }

    static constexpr const char* kMine = "My parts";
    // Puts a part in kits/My parts.chisel. False = says why in `msg`; true = msg says where it went.
    bool add_mine(const PartSource& s, const std::string& name, std::string& msg);

private:
    void builtin_(bool uv_ball);
    void load_(const std::string& path);
    bool made_ = false, uv_ball_ = false;
    std::string seen_;     // the folder's files and dates when last read
    size_t builtin_kits_ = 0, builtin_parts_ = 0;
};
KitLibrary& kit_library();

// The starter kits' meshes (kit_parts.cpp): closed, outward, +Y up, any size.
struct StarterPart { const char* kit; const char* name; Mesh (*make)(); bool cut, half; };
extern const StarterPart kStarterParts[];
extern const int kStarterPartCount;
