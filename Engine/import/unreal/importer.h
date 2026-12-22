#ifndef CGE_UNREAL_IMPORTER_H
#define CGE_UNREAL_IMPORTER_H

#include <cge_export.h>

#include <string>
#include <vector>

#include "../importer.h"

namespace CGE{

namespace Unreal{

//! imports an Unreal Engine 4 project's static meshes, with their materials and textures, as glTF models and PNG textures, and its levels as CGE levels
/*! source is the project: its folder or a zip of it (ProjectFiles), with
    the .uproject and the Content folder, or its .uproject file (its folder
    is the project). options.selection chooses static meshes and levels by
    their asset paths ("/Game/Maps/Hall"); a chosen level brings the meshes
    it places. Without a selection, all are imported. target is a folder in the file
    system; the files are written below it at their paths in the project's
    content ("/Game/Meshes/SM_Bed" becomes Meshes/SM_Bed.gltf with
    Meshes/SM_Bed.bin). The same project gives the same files (sorted, no
    dates). false (with error) only if nothing could be imported (the source
    can't be read, the target can't be written); assets that can't be
    imported are listed in the report.

    Meshes: every static mesh of the content, from the FBX file it was
    imported from when that is still there unchanged (its name in the
    mesh's import data, or the mesh's own name, next to the package; its MD5
    as the import data says), otherwise from the package's own source
    geometry (MeshDescription). All of a file's meshes are joined into one,
    as Unreal does. Unreal's space (left-handed, z up, centimetres) becomes
    the engine's (x, z, y in metres, y up); the first UV set is kept, a
    second one (for lightmaps) is left out. Each model is one node named
    after the asset, with one mesh whose submeshes (glTF primitives) are the
    mesh's material slots in their order (StaticMaterials; a slot without
    triangles has none).

    Materials: a material instance (or a material) becomes a glTF
    metallic-roughness material, named after it. Its parameters are
    collected along its parents to the master material (whose parameter
    expressions give the defaults); the blend mode, two-sidedness and opacity
    mask clip value are the master's, unless an instance overrides them.
    Master materials are node graphs, which aren't run: the parameters get
    their roles from their names and the textures' settings.
    - Textures: a name with "normal" or a TC_Normalmap texture is the normal
      map; "ORM", "AORM" or a TC_Masks texture that isn't sRGB the
      occlusion (red), roughness (green) and metalness (blue); "emissive"
      the emissive texture; "base color", "albedo", "diffuse" or another
      sRGB texture the base colour; "opacity" or "alpha" the opacity. Where
      several fit one role, the first by name is taken.
    - Numbers and colours: "roughness" and "metallic" scalars where there is
      no ORM texture (else 0.5 and 0); a "color" vector as the base colour
      where there is no base colour texture; an emissive vector and scalar
      as the emissive colour and strength. Unreal's colours are linear.
    - Masked and translucent materials take their alpha from the base colour
      texture if its alpha isn't all opaque, else from the ORM texture's,
      else from the opacity texture's red.
    The mapping overrides this per master material or material:
    \code
    { "masters": { "M_Master": { rules } },
      "materials": { "MI_Lamp": { rules } } }
    \endcode
    keyed by the asset's name or path ("/Game/Materials/M_Master"). The
    rules: "baseColorTexture", "normalTexture", "ormTexture" (occlusion and
    metallic-roughness), "occlusionTexture", "metallicRoughnessTexture",
    "emissiveTexture", "opacityTexture" (a texture parameter's name, or null
    for none); "opacityChannel" ("r", "g", "b" or "a"); "baseColorFactor",
    "tint" (multiplied into the base colour), "emissiveFactor" (a vector
    parameter's name or [r, g, b(, a)], linear); "metallic", "roughness",
    "occlusionStrength", "normalScale", "emissiveStrength", "alphaCutoff" (a
    scalar parameter's name or a number); "alphaMode" ("opaque", "mask",
    "blend"); "doubleSided" (true or false); and "variants", a list of rules
    with "when": {"switch name": true or false}, applied in order where the
    material's static switches match. A master's rules apply first, then the
    material's; a rule replaces what the names gave.

    Textures: each used texture's source image (PNG or raw) is written as
    PNG at 8 bits per channel: BGRA sources with red and blue swapped back
    (Unreal stores them blue first, also as PNG),
    16 bits down to 8, normal maps with green turned over (Unreal's are
    DirectX-style, glTF's OpenGL-style; not for textures Unreal flips
    itself), alpha left out where the texture doesn't use it
    (CompressionNoAlpha) or it is opaque throughout. A texture used in
    another way than its own gets a file of its own: one that isn't sRGB as
    a base colour (converted to sRGB, _srgb), a base colour with the alpha
    of another texture (_alpha_<texture>_<channel>). Textures not used by
    the imported materials aren't written.

    Levels: each level (.umap) of the content becomes a CGE level (Level's
    JSON) at its path with ".json" ("/Game/Maps/Hall" becomes Maps/Hall.json),
    naming the models and textures by options.assetFolder. Its static mesh
    actors become copies of their models, in the place, turn and size of
    their component (along the components they are attached to; a negative
    scale mirrors, and is noted); materials put in place of a mesh's
    (OverrideMaterials) become the level's materials, assigned to the copy's
    slots. Each foliage instance becomes a copy, below a plain node per
    foliage mesh. Unreal's own basic shapes (/Engine/BasicShapes: Plane,
    Cube, Sphere, Cylinder, Cone) are written as models of their own
    (Engine/BasicShapes/Plane.gltf, ...). Lights: point, spot and
    directional lights as they are, rect lights as spot lights (the barn
    doors' angle, else the half space before them); the colour is the
    light's colour (and its temperature's), its brightness options.lightScale
    times its lux (directional) or, for the others, the engine's falloff
    1/(1 + a d^2) with a = 1/(lightScale * candelas), so the light falls off
    with the inverse square of the distance in metres, and the light's
    radius is Unreal's attenuation radius (metres), where the falloff is
    windowed to zero as in Unreal. Each light keeps Unreal's values as
    properties: "mobility" (static, stationary, movable), "castShadows",
    "intensity" (candelas, or lux), and a rect light's "sourceWidth" and
    "sourceHeight". The sky
    light becomes the level's sky light (its colour, with pi times
    options.lightScale times its intensity as the strength, as from a white
    sky: what it captured isn't taken), and a plain node with its "light"
    (sky), "intensity", "color" and "mobility". Cine cameras and
    cameras become the level's cameras with their vertical field of view,
    the first one the start camera. The outliner's folders (FolderPath) are
    plain nodes, an actor attached to another is below it, and markers
    (PlayerStart, TargetPoint, Note) are plain nodes. The other actors
    (decals, fog, reflection captures, volumes, emitters, sequences,
    blueprints, brushes) and the baked lighting are left out and counted in
    the notes. */
CGE_API bool importProject(const std::string& source, const std::string& target, const ImportOptions& options, ImportReport& report, std::string& error,
                           ImportProgress* progress = nullptr);

//! The importer of Unreal Engine 4 projects (importProject) for the editor's import
/*! It takes a project's folder (with its .uproject or Content folder at the
    top), its .uproject file, or a zip of the project. scan lists the static
    meshes (models), the materials and material instances, the textures and
    the levels of the content. */
class CGE_API ProjectImporter : public Importer{
public:
  std::string getName() const override {return "Unreal Engine 4";}
  std::string getSourceDescription() const override {return "an Unreal Engine 4 project: its folder, its .uproject or a zip of it";}
  bool canImport(const std::string& source) const override;
  bool takesMapping() const override {return true;}
  bool scan(const std::string& source, ImportContents& contents, std::string& error, ImportProgress* progress = nullptr) override;
  bool run(const std::string& source, const std::string& target, const ImportOptions& options, ImportReport& report,
           std::string& error, ImportProgress* progress = nullptr) override{
    return importProject(source, target, options, report, error, progress);
  }
};

}

}

#endif
