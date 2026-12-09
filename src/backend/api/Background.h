#pragma once
// Backend API module — GENERATED forwarder by
// tools/codegen/generate_backend_api.py. DO NOT EDIT.
//
// Background skybox render forward/backward: spherical harmonics and spherical Voronoi; a viewer's equirectangular picture.
//
// Authoritative declarations live in the per-kernel headers included below
// (declaration sections generated from /*[AutoHeaderGeneratorExport]*/
// markers by generate_headers.py; CUDA-include-free via BackendTypes.h).
// Implementations: the .cu files next to each header (CUDA) and
// backend/vulkan/kernels/ (SPIR-V pipeline dispatch). See backend/README.md.

#include "kernels/background/BackgroundSphericalHarmonics.cuh"
#include "kernels/background/BackgroundSphericalVoronoi.cuh"
#include "kernels/background/BackgroundImage.cuh"
