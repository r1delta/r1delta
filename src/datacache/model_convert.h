// Origin: C:\Users\r3muxd\tmp\r2port\modelconv. R2 static model converter bundled in r1delta under GPL-3.0.
// Copyright (c) 2022, rexx
// Copyright (c) 2023, rexx
// Licensed under GPL-3.0-only.
// Adapted from rmdlconv/src/studio/model/mdl_52.cpp, mdl_53.cpp, studio.h,
// and optimize.h. This is an independent static-model converter for R2 MDL
// v53 input and R1 MDL v52 output.
#pragma once

#include "tier0/platform.h"
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace r2port::modelconv {

// Layer mask and ramp of a blend-to-transparent overlay material (r2tex::Material::fadeMaskGuid / fadeRampMilli).
struct FadeMask {
    float ramp = 0.0f;
    uint32 width = 0, height = 0;
    std::vector<uint8> plane;   // mask red, width x height
};

struct ModelInput {
    std::span<const uint8> mdl;
    // Optional detached inputs. When MDL v53 contains embedded companion data,
    // the embedded data is used. These spans are used only if the embedded
    // section is absent.
    std::span<const uint8> vvd;
    std::span<const uint8> vtx;
    std::span<const uint8> vvc;
    std::span<const uint8> phy;
    // Optional. R1's VertexLitGeneric has no layer blend, so a blend-to-transparent overlay material on a model is drawn with
    // $vertexalpha and its R2 opacity 1 - saturate((k + 1) a - k (1 - m)) is written into the VVC alpha of the vertices of its meshes
    // (a = the R2 vertex alpha, m = the mask at the vertex UV, bilinear, wrapped). Called with each material name a mesh can resolve
    // to (texture directory + texture name, forward slashes, no r2m/ prefix); returns true and fills the mask for an overlay.
    std::function<bool(const std::string& material, FadeMask& fade)> fadeMaterial;
};

struct ModelOutput {
    std::vector<uint8> mdl;
    std::vector<uint8> vvd;
    std::vector<uint8> vtx;
    std::vector<uint8> vvc;
    std::vector<uint8> phy;
    // Human-readable account of the animation outcome ("animated: ..." or "bind pose only: reason");
    // empty for plain static models. Informational only.
    std::string note;
};

// Converts the bounded static subset supported by this library. On failure,
// error contains a specific reason and output is cleared.
bool ConvertModelR2ToR1(const ModelInput& input, ModelOutput& output, std::string& error);

// Lists the materials a converted model refers to, as R1 resolves them: "r2m/" + each texture name joined
// with every texture directory, forward slashes, case preserved, de-duplicated (the converter renames all
// model materials into the r2m/ namespace). The caller resolves them under materials/ with a .vmt
// extension; the R2 material is the name without the r2m/ prefix.
bool ListModelMaterials(std::span<const uint8> r2Mdl, std::vector<std::string>& names, std::string& error);

// Checks structural bounds and the matching MDL/VVD/VTX/VVC checksums expected
// by the R1 model loader. This does not call or emulate the R1 engine.
bool VerifyModelR1(const ModelOutput& model, std::string& error);

} // namespace r2port::modelconv
