#pragma once

#include "core/AtomicFile.h"

#include <deque>

namespace meshing {

class MeshOutputFiles {
public:
    // Add the main file first, then the sidecars it references.
    std::ostream& add(const std::filesystem::path& path);
    void publish();

private:
    struct Output {
        explicit Output(const std::filesystem::path& path);
        ~Output();

        void back_up();
        void restore();

        std::filesystem::path destination;
        spirula::AtomicOutputFile staged;
        std::filesystem::path backup_dir;
        bool keep_backup = false;
    };

    std::deque<Output> files_;
};

}  // namespace meshing
