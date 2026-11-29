#pragma once
#include "LevelLoader.hpp"
#include <nlohmann/json_fwd.hpp>

namespace Eugenix
{
    [[nodiscard]] LoadedLevel LoadLevelDocument(std::span<const std::uint8_t> data,
                                                const std::filesystem::path& path,
                                                const std::filesystem::path& environmentOverride,
                                                const IFileSystem* files,
                                                const EntityClassRegistry* classes);
    [[nodiscard]] nlohmann::ordered_json
    ApplyLevelEdits(std::span<const std::uint8_t> data,
                    LoadedLevel& level,
                    std::span<const std::size_t> editedTransforms,
                    std::span<const LevelEventAddress> editedIoSources);
    [[nodiscard]] std::vector<std::uint8_t> SerializeLevel(const nlohmann::ordered_json& document);
    void AcceptLevelIoEdits(LoadedLevel& level, std::span<const LevelEventAddress> editedIoSources);

    void InsertLevelEntity(nlohmann::ordered_json& document,
                           const LevelEntityCreation& creation,
                           const EntityClass* definition = nullptr,
                           std::span<const std::string> properties = {});
    void EraseLevelEntity(nlohmann::ordered_json& document,
                          const InspectionEntity& expected,
                          const EntityClass* definition,
                          const EntityClassRegistry* classes);
    void RenameLevelEntity(nlohmann::ordered_json& document,
                           const InspectionEntity& expected,
                           std::string_view newName,
                           const EntityClass* definition,
                           const EntityClassRegistry* classes);
    [[nodiscard]] std::string DuplicateLevelEntity(nlohmann::ordered_json& document,
                                                   const InspectionEntity& expected,
                                                   const EntityClass* definition);
    void SetLevelEntityProperties(nlohmann::ordered_json& document,
                                  const InspectionEntity& expected,
                                  const EntityClass& definition,
                                  std::span<const std::string> properties);
} // namespace Eugenix
