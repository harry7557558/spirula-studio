#include "sam/model/TorchNames.h"

#include <utility>

namespace sam {
namespace {

// Python's str.replace: every non-overlapping match, left to right.
void replace(std::string& s, const std::string& from, const std::string& to) {
    for (size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + to.size()))
        s.replace(at, from.size(), to);
}

const char* const kSkip[] = {"attn_mask", ".dac_", "_dn_", "text_projection"};

const std::pair<const char*, const char*> kRules[] = {
    {"detector.backbone.vision_backbone.trunk.", "vit."},
    {".mlp.fc1.", ".mlp.lin1."},
    {".mlp.fc2.", ".mlp.lin2."},
    {"detector.backbone.vision_backbone.convs.", "neck.det."},
    {"detector.backbone.vision_backbone.sam2_convs.", "neck.trk."},
    {"detector.backbone.language_backbone.encoder.transformer.resblocks.", "text.blocks."},
    {"detector.backbone.language_backbone.encoder.token_embedding.", "text.token_embed."},
    {"detector.backbone.language_backbone.encoder.positional_embedding", "text.pos_embed"},
    {"detector.backbone.language_backbone.encoder.ln_final.", "text.ln_final."},
    {"detector.backbone.language_backbone.resizer.", "text.resizer."},
    {".attn.in_proj_weight", ".attn.in_proj.weight"},
    {".attn.in_proj_bias", ".attn.in_proj.bias"},
    {".mlp.c_fc.", ".mlp.fc1."},
    {".mlp.c_proj.", ".mlp.fc2."},
    {"detector.transformer.encoder.layers.", "fenc.layers."},
    {".cross_attn_image.", ".ca."},
    {"detector.transformer.decoder.layers.", "ddec.layers."},
    {"detector.transformer.decoder.", "ddec."},
    {".cross_attn.", ".ca."},
    {".self_attn.", ".sa."},
    {".catext_norm.", ".norm_ca_text."},
    {"detector.geometry_encoder.", "geom."},
    {"geom.encode.", "geom.layers."},
    {"detector.segmentation_head.", "seg."},
    {"detector.dot_prod_scoring.", "scoring."},
    {"tracker.transformer.encoder.layers.", "mem_attn.layers."},
    {"tracker.transformer.encoder.norm.", "mem_attn.norm."},
    {"tracker.maskmem_backbone.", "mem_enc."},
    {"mem_enc.fuser.layers.", "mem_enc.fuser."},
    {"mem_enc.mask_downsampler.encoder.", "mem_enc.ds."},
    {"tracker.sam_prompt_encoder.", "sam_pe."},
    {"sam_pe.pe_layer.positional_encoding_gaussian_matrix", "sam_pe.pe_gaussian"},
    {"sam_pe.mask_downscaling.", "sam_pe.mask_ds."},
    {"tracker.sam_mask_decoder.", "sam_dec."},
    {"sam_dec.transformer.layers.", "sam_dec.twoway."},
    {"sam_dec.transformer.final_attn_token_to_image.", "sam_dec.final_attn."},
    {"sam_dec.transformer.norm_final_attn.", "sam_dec.final_norm."},
    {"sam_dec.output_upscaling.", "sam_dec.upscale."},
    {"sam_dec.output_hypernetworks_mlps.", "sam_dec.hyper."},
    {"tracker.obj_ptr_proj.", "obj_ptr_proj."},
    {"tracker.obj_ptr_tpos_proj.", "obj_ptr_tpos_proj."},
    {"tracker.no_obj_ptr", "no_obj_ptr"},
    {"tracker.no_mem_embed", "no_mem_embed"},
    {"tracker.no_mem_pos_enc", "no_mem_pos_enc"},
    {"tracker.no_obj_embed_spatial", "no_obj_embed_spatial"},
    {"tracker.maskmem_tpos_enc", "mem_enc.tpos_enc"},
    {"tracker.mask_downsample.", "trk_mask_ds."},
    {"detector.", "det."},
    {"tracker.", "trk."},
};

}  // namespace

std::string sam3_ggml_name(const std::string& torch_name) {
    for (const char* s : kSkip)
        if (torch_name.find(s) != std::string::npos) return {};
    std::string k = torch_name;
    for (const auto& r : kRules) replace(k, r.first, r.second);
    return k;
}

}  // namespace sam
