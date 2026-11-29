#pragma once
#include "LevelLoader.hpp"
#include <nlohmann/json_fwd.hpp>

namespace Eugenix
{
    [[nodiscard]] LoadedLevel LoadLevelDocument(std::span<const std::uint8_t> data,
                                                const std::filesystem::path& path,
                                                const std::filesystem::path& environmentOverride,
                                                const IFileSystem* files);
    [[nodiscard]] nlohmann::ordered_json
    ApplyLevelEdits(std::span<const std::uint8_t> data,
                    LoadedLevel& level,
                    std::span<const std::size_t> editedTransforms,
                    std::span<const std::size_t> editedIoSources);
    [[nodiscard]] std::vector<std::uint8_t> SerializeLevel(const nlohmann::ordered_json& document);
    void AcceptLevelIoEdits(LoadedLevel& level, std::span<const std::size_t> editedIoSources);

    void InsertLevelEntity(nlohmann::ordered_json& document, const LevelEntityCreation& creation);
    void EraseLevelEntity(nlohmann::ordered_json& document, const InspectionEntity& expected);
    void RenameLevelEntity(nlohmann::ordered_json& document,
                           const InspectionEntity& expected,
                           std::string_view newName);
    [[nodiscard]] std::string DuplicateLevelEntity(nlohmann::ordered_json& document,
                                                   const InspectionEntity& expected);
} // namespace Eugenix
