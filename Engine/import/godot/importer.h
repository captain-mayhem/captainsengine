#ifndef CGE_GODOT_IMPORTER_H
#define CGE_GODOT_IMPORTER_H

#include <cge_export.h>

#include <string>

#include "../importer.h"

namespace CGE{

namespace Godot{

//! imports a Godot 4 project's 3D scenes as glTF models and CGE levels, with their materials and textures
/*! source is the project: its folder, its project.godot, or a zip with
    project.godot at its top or one folder down. Scenes and files are named
    by their res:// paths ("res://props/rock.tscn"), which
    options.selection chooses from; without a selection, everything is
    imported. Files are written below target at their paths in the project
    ("res://props/rock.tscn" becomes props/rock.gltf with props/rock.bin, a
    level "res://levels/main.tscn" levels/main.json). The same project gives
    the same files. false (with error) only if nothing could be imported (the
    source isn't a Godot project, the target can't be written); what couldn't
    be imported is in the report.

    Scenes: a scene (.tscn) with MeshInstance3D nodes and no instanced
    scenes, lights, cameras or bodies is a model; another scene with 3D nodes is a
    level; a scene without 3D nodes is left out. Godot's space is the
    engine's (y up, right-handed, metres), so transformations are taken as
    they are (Transform3D's basis is written row by row).

    Meshes: an ArrayMesh is taken from the glTF file (.gltf, .glb) of the
    project it was imported from: its resource_name is the file's name, '_'
    and the glTF mesh's name, with Godot's '_' for '.', ':', '@', '/', '"'
    and '%' ("meshes_Icosphere_001" is the mesh "Icosphere.001" of
    meshes.glb), or the mesh's name alone. Its surfaces are the glTF mesh's
    primitives in their order, each with the surface's material. An ArrayMesh
    without its glTF is left out (Godot's own vertex format isn't decoded).
    Godot's primitive meshes (PlaneMesh, QuadMesh, BoxMesh, SphereMesh,
    CylinderMesh, CapsuleMesh) are made with their sizes. A MeshInstance3D's
    material_override, then surface_material_override/<n>, replace the
    mesh's materials.

    Materials: StandardMaterial3D and ORMMaterial3D become metallic-roughness
    materials: albedo_color (sRGB) and albedo_texture, metallic, roughness,
    orm_texture (occlusion, roughness, metalness), normal_texture and
    normal_scale (with normal_enabled), emission, emission_energy_multiplier
    and emission_texture (with emission_enabled), ao_texture (with
    ao_enabled), transparency (alpha: blend; scissor and hash: mask at
    alpha_scissor_threshold; depth pre-pass: blend) and cull_mode (disabled:
    double-sided). Separate metallic and roughness textures, UV scales and
    offsets, unshaded shading and the other features are noted and left out.
    Other materials (ShaderMaterial, ...) are grey, and noted.

    Textures: the image files the materials use (PNG, JPEG) are copied,
    halved to options.maxTextureSize (and then written as PNG) if they are
    larger.

    Levels: a level's nodes become the level's nodes, in their order, with
    their names and transformations. An instanced model scene becomes a copy
    of its model; another instanced scene is taken in as its nodes. A
    MeshInstance3D of the level gets a model of its own (the scene's path,
    '_' and the node's path in the scene with '_' for '/': the node
    Island/Water of levels/main.tscn is levels/main_Island_Water.gltf).
    DirectionalLight3D, OmniLight3D and SpotLight3D become directional, point and spot lights:
    light_color times light_energy (at most white), omni_range or spot_range
    as the radius, spot_angle as the cutoff, a falloff of 1/(1 + d^2) (Godot's
    attenuation is approximated); the lights keep "energy", "range",
    "attenuation" and "castShadows" as properties. Camera3D becomes a camera
    with its fov, near and far, the current one (else the first) the start
    camera. Other nodes (WorldEnvironment, AnimationPlayer, ...) are plain nodes with their class as the property
    "godotClass"; a node's script is its property "script" (its res://
    path); a WorldEnvironment keeps its ambient light as "ambientColor" and
    "ambientEnergy", and the light from everywhere it makes (the background
    colour's, or the ambient colour's and a ProceduralSkyMaterial's by the
    sky's contribution) is the level's sky light. What is left out is counted in the notes.

    Bodies: StaticBody3D, AnimatableBody3D, CharacterBody3D, RigidBody3D and
    Area3D are static, kinematic, character and rigid bodies and areas
    (PhysicsBody), with their layers, their physics material's friction and
    bounce, a character's floor_max_angle and floor_snap_length, a rigid
    body's mass, gravity_scale, damping (the project's default added, unless
    it is replaced), custom centre of mass, lock_rotation and continuous_cd; a frozen rigid body is
    a static one. The bodies that move aren't static nodes (SceneNode::isStatic).
    A CollisionShape3D right below one is a node with a
    collider: box, sphere, capsule, cylinder and convex polygon with their
    numbers; a concave polygon's triangles become a model file next to the
    scene ("levels/main_<the shape's id>.gltf"). Disabled shapes, the other
    shapes (height maps, world boundaries, separation rays) and
    CollisionPolygon3D are noted and left out.

    Other files: without a selection, the project's images, sounds, music
    and fonts (.png, .jpg, .jpeg, .wav, .ogg, .mp3, .flac, .ttf, .otf), and
    the glTF files no scene uses (with the files they name), are copied as
    they are. Godot's own files (.import, .tscn, .tres, .gd, ...) and the
    folders starting with '.' are not. */
CGE_API bool importProject(const std::string& source, const std::string& target, const ImportOptions& options, ImportReport& report, std::string& error,
                           ImportProgress* progress = nullptr);

//! The importer of Godot 4 projects (importProject) for the editor's import
/*! It takes a project's folder (with project.godot at its top), its
    project.godot, or a zip with project.godot at its top or one folder down.
    scan lists the model scenes and glTF files (models), the materials
    ("res://props/rock.tscn::Bark", or the .tres), the images (textures)
    and the level scenes (levels). */
class CGE_API ProjectImporter : public Importer{
public:
  std::string getName() const override {return "Godot 4";}
  std::string getSourceDescription() const override {return "a Godot 4 project: its folder, its project.godot or a zip of it";}
  bool canImport(const std::string& source) const override;
  bool scan(const std::string& source, ImportContents& contents, std::string& error, ImportProgress* progress = nullptr) override;
  bool run(const std::string& source, const std::string& target, const ImportOptions& options, ImportReport& report,
           std::string& error, ImportProgress* progress = nullptr) override{
    return importProject(source, target, options, report, error, progress);
  }
  //! project.godot's settings: the name, the main scene, the window (size, full screen, stretch mode and aspect), the physics ticks per second, the gravity and the input map
  /*! The input map's own actions, not Godot's built-in ones (ui_accept, ...)
      unless the project changes them. Keys, mouse buttons, gamepad buttons
      and axes become InputAction's names; a key's modifiers (Ctrl+S) and
      other events are noted. Settings the file doesn't name have Godot's
      defaults (a window of 1152x648). */
  bool readSettings(const std::string& source, ProjectSettings& settings, std::vector<std::string>& notes) override;
};

}

}

#endif
