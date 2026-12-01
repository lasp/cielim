// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The glTF mesh loader.

module;

#include <array>
#include <cstdint>
#include <filesystem>
#include <format> // This can be replaced with fmt when C1116 is fixed.
#include <string>
#include <vector>

#include <fastgltf/core.hpp>
#include <fastgltf/tools.hpp>

export module cielim.mesh:loader;

import cielim.error;
import cielim.result;
// import cielim.utils; This causes C1116 with MSVC 14.51, can be re-introduced when compiler bug is fixed.
import :elements;

export namespace cielim::mesh {

/// Loads mesh data from glTF format.
class Loader {
public:
    Loader() = default;

    // Delete copy constructors.
    Loader(const Loader&) = delete;
    auto operator=(const Loader&) -> Loader& = delete;

    // Use default move constructors.
    Loader(Loader&&) = default;
    auto operator=(Loader&&) -> Loader& = default;

    /// Loads mesh data from a glTF binary (.glb) file on disk.
    ///
    /// Only the first primitive of the first mesh in the file is loaded.
    ///
    /// @param path The path to the .glb file.
    /// @return A `MeshData` object on success or an error on failure.
    static auto load_mesh(const std::filesystem::path& path) -> Result<MeshData> {
        const std::string file_name = path.filename().string();

        fastgltf::Parser parser;

        auto data_result = fastgltf::GltfDataBuffer::FromPath(path);

        if (data_result.error() != fastgltf::Error::None) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::MeshError::MeshLoadError),
                    .detail = std::format(
                        "'{:s}': {:s}",
                        file_name,
                        error::sanitize_fragment(std::string(fastgltf::getErrorMessage(data_result.error())))
                    ),
                }
            );
        }

        auto asset_result
            = parser.loadGltf(data_result.get(), path.parent_path(), fastgltf::Options::LoadExternalBuffers);

        if (asset_result.error() != fastgltf::Error::None) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::MeshError::MeshLoadError),
                    .detail = std::format(
                        "'{:s}': {:s}",
                        file_name,
                        error::sanitize_fragment(std::string(fastgltf::getErrorMessage(asset_result.error())))
                    ),
                }
            );
        }

        fastgltf::Asset& gltf_asset = asset_result.get();

        MeshData mesh_data;

        // TODO: We are assuming that there is only a single object in the file, this could be made more robust by
        // allowing the user to specify which mesh and primitive to load.
        const auto& primitive = gltf_asset.meshes[0].primitives[0];

        // Populate mesh data vertex positions.

        const fastgltf::Attribute* position_iterator = primitive.findAttribute("POSITION");

        if (position_iterator == primitive.attributes.end()) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::MeshError::MalformedMesh),
                    .detail = std::format("'{:s}': missing vertex positions", file_name),
                }
            );
        }

        const fastgltf::Accessor& position_accessor = gltf_asset.accessors[position_iterator->accessorIndex];

        mesh_data.vertices.resize(position_accessor.count);

        fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
            gltf_asset, position_accessor, [&](const fastgltf::math::fvec3 v, const size_t slot) -> void {
                mesh_data.vertices[slot].position = {v.x(), v.y(), v.z()};
            }
        );

        // Populate mesh data vertex normals.

        const fastgltf::Attribute* normal_iterator = primitive.findAttribute("NORMAL");

        if (normal_iterator == primitive.attributes.end()) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::MeshError::MalformedMesh),
                    .detail = std::format("'{:s}': missing vertex normals", file_name),
                }
            );
        }

        const fastgltf::Accessor& normal_accessor = gltf_asset.accessors[normal_iterator->accessorIndex];

        if (normal_accessor.count != position_accessor.count) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::MeshError::MalformedMesh),
                    .detail = std::format("'{:s}': vertex position and normal counts do not match", file_name),
                }
            );
        }

        fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
            gltf_asset, normal_accessor, [&](const fastgltf::math::fvec3 n, const size_t slot) -> void {
                mesh_data.vertices[slot].normal = {n.x(), n.y(), n.z()};
            }
        );

        // Populate mesh data indices.

        const fastgltf::Accessor& index_accessor = gltf_asset.accessors[primitive.indicesAccessor.value()];

        if (index_accessor.count == 0) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::MeshError::MalformedMesh),
                    .detail = std::format("'{:s}': missing triangle indices", file_name),
                }
            );
        }

        if (index_accessor.count % 3 != 0) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::MeshError::MalformedMesh),
                    .detail
                    = std::format("'{:s}': index count {} is not a multiple of 3", file_name, index_accessor.count),
                }
            );
        }

        mesh_data.indices.resize(index_accessor.count);

        fastgltf::iterateAccessorWithIndex<uint32_t>(
            gltf_asset, index_accessor, [&](const uint32_t index, const size_t slot) -> void {
                mesh_data.indices[slot] = index;
            }
        );

        /*utils::log::info(
            "Loaded mesh '{}' ({} vertices, {} indices)", file_name, mesh_data.vertices.size(), mesh_data.indices.size()
        );*/

        return mesh_data;
    }
};

} // namespace cielim::mesh
