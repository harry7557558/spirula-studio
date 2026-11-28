#include "app/gui/render/ModelSource.h"

#include "data/DatasetParser.h"

namespace gui::render {

SourceView source_view_of(SplatViewer& m) {
    SourceView v;
    v.key = m.scene_key();
    spirula::Sim3 file_to_norm;
    switch (m.kind()) {
        case SplatViewer::Kind::Points: {
            v.kind = SourceView::Points;
            v.ds = &m.points();
            v.post = &m.post();
            double T[16], A[16];
            for (int k = 0; k < 16; k++) T[k] = v.ds->train_to_normalized[k];
            dsparse::invert_affine4x4(T, A);
            double a[12];
            for (int k = 0; k < 12; k++) a[k] = A[k];
            file_to_norm = spirula::Sim3::from_3x4(a);
            break;
        }
        case SplatViewer::Kind::Mesh:
            v.kind = SourceView::Mesh;
            v.mesh = &m.mesh();
            for (int k = 0; k < 12; k++) v.mesh_t2n[k] = m.mesh_to_normalized()[k];
            file_to_norm = spirula::Sim3::from_3x4(m.mesh_to_normalized());
            break;
        default: {
            v.kind = SourceView::Splats;
            float t[12];
            m.to_view_frame(t);
            file_to_norm = spirula::Sim3::from_3x4(t);
            v.cfg = m.render_config();
            v.hooks = m.make_hooks();
            v.file = m.file();
            v.sh_max = m.sh_degree();
            v.gamut = m.gamut();
            v.transfer = m.transfer();
            v.linear = m.linear_color();
            break;
        }
    }
    v.file_to_norm = file_to_norm;
    v.norm_to_world = file_to_norm.inverse();
    return v;
}

}  // namespace gui::render
