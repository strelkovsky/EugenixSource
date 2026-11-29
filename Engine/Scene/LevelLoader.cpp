#include "LevelDocument.hpp"
#include "FileSystem/FileIO.hpp"
#include "Graphics/TransformMatrix.hpp"
#include "Resources/ResourceCache.hpp"
#include "SceneLighting.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace Eugenix
{
    namespace
    {
        using Json = nlohmann::json;
        using OrderedJson = nlohmann::ordered_json;
        using Vector = std::array<float, 3>;
        using Spawns = std::unordered_map<std::string, SceneCameraSpawn>;
        constexpr auto& EntityTypes = BuiltInEntityTypes;

        void ExpectObject(const Json& value, std::string_view name)
        {
            if (!value.is_object())
                throw std::runtime_error(std::string(name) + " must be an object");
        }

        float Number(const Json& value, std::string_view name)
        {
            if (!value.is_number())
                throw std::runtime_error(std::string(name) + " must be a number");
            const double number = value.get<double>();
            if (!std::isfinite(number) || std::abs(number) > std::numeric_limits<float>::max())
                throw std::runtime_error(std::string(name) + " is out of range");
            return static_cast<float>(number);
        }

        Vector VectorValue(const Json& value, std::string_view name)
        {
            if (!value.is_array() || value.size() != 3)
                throw std::runtime_error(std::string(name) + " must contain three numbers");
            return {Number(value[0], name), Number(value[1], name), Number(value[2], name)};
        }

        float ReadNumber(const Json& object, const char* key, float initial)
        {
            const auto value = object.find(key);
            return value == object.end() ? initial : Number(*value, key);
        }

        Vector ReadVector(const Json& object, const char* key, Vector initial)
        {
            const auto value = object.find(key);
            return value == object.end() ? initial : VectorValue(*value, key);
        }

        float Radians(float degrees)
        {
            return std::remainder(degrees, 360.0f) * (std::numbers::pi_v<float> / 180.0f);
        }

        const std::string& ReadString(const Json& value, std::string_view name)
        {
            if (!value.is_string())
                throw std::runtime_error(std::string(name) + " must be a nonempty string");
            const auto& text = value.get_ref<const std::string&>();
            if (text.empty() || text.find('\0') != std::string::npos)
                throw std::runtime_error(std::string(name) + " must be a nonempty string");
            return text;
        }

        std::filesystem::path AssetPath(const Json& value, const std::filesystem::path& levelPath)
        {
            const auto& text = ReadString(value, "Asset path");
            const auto asset = std::filesystem::path(std::u8string(text.begin(), text.end()));
            return ResolveFileReference(levelPath, asset);
        }

        SceneCameraSpawn ReadCameraPose(const Json& object, SceneCameraSpawn camera = {})
        {
            if (const auto position = object.find("position"); position != object.end())
                camera.position = VectorValue(*position, "position");
            if (!camera.position)
                throw std::runtime_error("position is required");
            if (const auto yaw = object.find("yawDegrees"); yaw != object.end())
                camera.yaw = Radians(Number(*yaw, "yawDegrees"));
            if (const auto pitch = object.find("pitchDegrees"); pitch != object.end())
            {
                const float degrees = Number(*pitch, "pitchDegrees");
                if (std::abs(degrees) > 89.0f)
                    throw std::runtime_error("pitchDegrees must be between -89 and 89");
                camera.pitch = Radians(degrees);
            }
            camera.orbitDistance = ReadNumber(object, "orbitDistance", camera.orbitDistance);
            if (!(camera.orbitDistance > 0.0f))
                throw std::runtime_error("camera.orbitDistance must be positive");
            return camera;
        }

        SceneCameraSpawn ReadCamera(const Json& object, const Spawns& spawns)
        {
            ExpectObject(object, "camera");
            const auto spawn = object.find("spawn");
            if (spawn == object.end())
                return ReadCameraPose(object);
            if (object.contains("position"))
                throw std::runtime_error("camera must specify either position or spawn");
            const auto& name = ReadString(*spawn, "camera.spawn");
            const auto start = spawns.find(name);
            if (start == spawns.end())
                throw std::runtime_error("camera.spawn does not refer to a spawn: " + name);
            return ReadCameraPose(object, start->second);
        }

        DirectionalLight ReadDirectionalLight(const Json& object)
        {
            ExpectObject(object, "directionalLight");
            const float intensity = ReadNumber(object, "intensity", 1.0f);
            if (intensity < 0.0f)
                throw std::runtime_error("directionalLight.intensity must be nonnegative");
            return MakeDirectionalLight(
                VectorValue(object.at("direction"), "directionalLight.direction"),
                intensity,
                ReadVector(object, "shadowCenter", {}),
                ReadVector(object, "shadowHalfExtent", {10.0f, 10.0f, 10.0f}));
        }

        PointLight ReadPointLight(const Json& object)
        {
            ExpectObject(object, "pointLight");
            const float range = Number(object.at("range"), "pointLight.range");
            // Дальняя плоскость должна находиться за ближней плоскостью точечной тени.
            if (!(range > 0.04f))
                throw std::runtime_error("pointLight.range must be greater than 0.04");
            const auto color = ReadVector(object, "color", {1.0f, 1.0f, 1.0f});
            const float intensity = ReadNumber(object, "intensity", 1.0f);
            if (intensity < 0.0f ||
                std::any_of(
                    color.begin(), color.end(), [](float channel) { return channel < 0.0f; }))
                throw std::runtime_error("pointLight color and intensity must be nonnegative");
            return {
                VectorValue(object.at("position"), "pointLight.position"), range, color, intensity};
        }

        Transform ReadTransform(const Json& object, Transform base = {})
        {
            const auto scale = ReadVector(object, "scale", base.scale);
            if (std::any_of(scale.begin(), scale.end(), [](float axis) { return axis == 0.0f; }))
                throw std::runtime_error("scale components must be nonzero");
            base.position = ReadVector(object, "position", base.position);
            base.scale = scale;
            if (object.contains("yawDegrees"))
                base.yaw = Radians(Number(object.at("yawDegrees"), "yawDegrees"));
            if (object.contains("pitchDegrees"))
                base.pitch = Radians(Number(object.at("pitchDegrees"), "pitchDegrees"));
            return base;
        }

        Vector OffsetPosition(Vector position, const Vector& offset)
        {
            for (std::size_t axis = 0; axis < position.size(); ++axis)
            {
                position[axis] += offset[axis];
                if (!std::isfinite(position[axis]))
                    throw std::runtime_error("position with offset is out of range");
            }
            return position;
        }

        struct ModelPlacements
        {
            LoadedLevel& level;
            const std::filesystem::path& levelPath;
            ResourceCache& resources;

            Transform Place(const Json& object,
                            const Transform* parent = nullptr,
                            std::optional<std::size_t>* animatedModel = nullptr)
            {
                ExpectObject(object, "model");
                const auto path = AssetPath(object.at("path"), levelPath);
                const auto transform = ReadTransform(object);
                std::shared_ptr<const SkeletalAnimation> rig;
                const auto instances = resources.LoadModel(path, &rig);
                const auto local =
                    parent ? std::optional{MakeTransformMatrix(transform)} : std::nullopt;
                if (rig)
                {
                    if (animatedModel)
                        *animatedModel = level.animatedModels.size();
                    level.animatedModels.push_back({std::move(rig), level.instances.size(), local});
                }
                // Повторные экземпляры делят ресурсы и сохраняют локальные матрицы узлов.
                for (auto instance : instances)
                {
                    instance.transform = transform;
                    if (parent)
                    {
                        // Матрица модели остаётся локальной относительно сущности.
                        instance.nodeMatrix =
                            instance.nodeMatrix
                                ? MultiplyTransformMatrices(*local, *instance.nodeMatrix)
                                : local;
                        instance.transform = *parent;
                    }
                    level.instances.push_back(std::move(instance));
                }
                return transform;
            }
        };

        template <typename ReadEntry>
        void ReadArray(const Json& array, std::string_view label, ReadEntry read)
        {
            if (!array.is_array())
                throw std::runtime_error(std::string(label) + " must be an array");
            for (std::size_t i = 0; i < array.size(); ++i)
            {
                try
                {
                    read(array[i], i);
                }
                catch (const std::exception& error)
                {
                    throw std::runtime_error(std::string(label) + "[" + std::to_string(i) +
                                             "]: " + error.what());
                }
            }
        }

        AxisAlignedBox ReadBox(const Json& object, const Vector& center)
        {
            const auto halfExtent = VectorValue(object.at("halfExtent"), "halfExtent");
            if (std::any_of(
                    halfExtent.begin(), halfExtent.end(), [](float half) { return half <= 0.0f; }))
                throw std::runtime_error("halfExtent components must be positive");
            const auto minimum =
                OffsetPosition(center, {-halfExtent[0], -halfExtent[1], -halfExtent[2]});
            const auto maximum = OffsetPosition(center, halfExtent);
            for (std::size_t axis = 0; axis < center.size(); ++axis)
                if (minimum[axis] >= maximum[axis])
                    throw std::runtime_error("Box bounds collapse at this position");
            return {minimum, maximum};
        }

        PlayerMovementSettings ReadPlayer(const Json& object)
        {
            ExpectObject(object, "player");
            PlayerMovementSettings player;
            player.halfWidth = ReadNumber(object, "halfWidth", player.halfWidth);
            player.height = ReadNumber(object, "height", player.height);
            player.eyeHeight = ReadNumber(object, "eyeHeight", player.eyeHeight);
            player.speed = ReadNumber(object, "speed", player.speed);
            player.stepHeight = ReadNumber(object, "stepHeight", player.stepHeight);
            if (player.halfWidth <= 0.0f || player.height <= 0.0f || player.eyeHeight <= 0.0f ||
                player.eyeHeight > player.height || player.speed <= 0.0f ||
                player.stepHeight < 0.0f)
                throw std::runtime_error("Invalid player dimensions, speed or step height");
            return player;
        }

        std::vector<LevelOutput>
        ReadOutputs(const Json& value, const std::string& label, const LoadedLevel& level)
        {
            const auto read = [&](const Json& object, const std::string& field, std::size_t index)
            {
                ExpectObject(object, field);
                const auto& name = ReadString(object.at("target"), field + ".target");
                const auto target = level.targets.find(name);
                if (target == level.targets.end())
                    throw std::runtime_error(field +
                                             ".target does not name an input target: " + name);
                const auto& inputName = ReadString(object.at("input"), field + ".input");
                const auto input = FindLevelInput(level, target->second, inputName);
                if (!input)
                    throw std::runtime_error(field + ".input is unsupported by " + name + ": " +
                                             inputName);
                float delay = 0.0f;
                if (const auto setting = object.find("delaySeconds"); setting != object.end())
                {
                    delay = Number(*setting, field + ".delaySeconds");
                    if (delay < 0.0f)
                        throw std::runtime_error(field + ".delaySeconds must be nonnegative");
                }
                std::string parameter;
                if (const auto setting = object.find("parameter"); setting != object.end())
                    parameter = ReadString(*setting, field + ".parameter");
                ValidateInputParameter(level, target->second, *input, parameter);
                return LevelOutput{target->second, *input, delay, index, std::move(parameter)};
            };

            if (!value.is_array())
                return {read(value, label, 0)};
            if (value.empty())
                throw std::runtime_error(label + " must contain at least one output");
            std::vector<LevelOutput> outputs;
            outputs.reserve(value.size());
            for (std::size_t i = 0; i < value.size(); ++i)
                outputs.push_back(read(value[i], label + "[" + std::to_string(i) + "]", i));
            return outputs;
        }

        template <typename Document>
        Document ParseEntityProperty(const EntityKey& key, std::string_view value)
        {
            if ((key.required && value.empty()) || value.find('\0') != std::string_view::npos)
                throw std::runtime_error("Invalid entity property: " + std::string(key.name));
            if (key.type == EntityKeyType::Text)
                return std::string(value);
            auto parsed = Document::parse(value, nullptr, false);
            if ((key.type == EntityKeyType::Boolean && !parsed.is_boolean()) ||
                (key.type == EntityKeyType::Number && !parsed.is_number()))
                throw std::runtime_error("Invalid entity property type: " + std::string(key.name));
            return parsed;
        }

        void ReadEntityClass(const Json& object,
                             const EntityClass& definition,
                             LevelEntityPlacement& placement)
        {
            placement.entityClass = &definition;
            for (const auto& key : definition.keys)
            {
                std::string value(key.defaultValue);
                if (const auto field = object.find(std::string(key.name)); field != object.end())
                    value =
                        key.type == EntityKeyType::Text ? field->get<std::string>() : field->dump();
                const auto parsed = ParseEntityProperty<Json>(key, value);
                placement.properties.push_back(key.type == EntityKeyType::Text ? std::move(value)
                                                                               : parsed.dump());
            }
            if (definition.sound)
                placement.sound = definition.sound(placement.properties);
        }

        Spawns ReadEntities(const Json& entities,
                            ModelPlacements& models,
                            const EntityClassRegistry* classes)
        {
            Spawns spawns;
            std::unordered_set<std::string> names;
            auto& level = models.level;
            ReadArray(
                entities,
                "entities",
                [&](const Json& object, std::size_t entityIndex)
                {
                    ExpectObject(object, "entity");
                    const auto& type = ReadString(object.at("type"), "type");
                    const auto& name = ReadString(object.at("name"), "name");
                    if (!names.insert(name).second)
                        throw std::runtime_error("Duplicate entity name: " + name);
                    auto& placement = level.placements.emplace_back();
                    placement.firstInstance = level.instances.size();
                    const auto* definition = classes ? classes->Find(type) : nullptr;

                    if (type == "spawn")
                    {
                        auto spawn = ReadCameraPose(object);
                        level.entities.push_back({name,
                                                  InspectionEntityKind::Spawn,
                                                  Transform{.position = *spawn.position,
                                                            .yaw = spawn.yaw,
                                                            .pitch = spawn.pitch}});
                        spawns.emplace(name, std::move(spawn));
                    }
                    else if (type == "door")
                    {
                        const float seconds = ReadNumber(object, "openSeconds", 1.0f);
                        if (seconds <= 0.0f)
                            throw std::runtime_error("openSeconds must be positive");
                        const auto offset = VectorValue(object.at("openOffset"), "openOffset");
                        const auto first = level.instances.size();
                        const auto transform = models.Place(object.at("model"));
                        const auto& closed = transform.position;
                        const auto opened = OffsetPosition(closed, offset);
                        if (opened == closed)
                            throw std::runtime_error("openOffset must move the door");
                        std::optional<AxisAlignedBox> collider;
                        if (const auto shape = object.find("collider"); shape != object.end())
                        {
                            ExpectObject(*shape, "collider");
                            const auto center = ReadVector(*shape, "position", {});
                            collider = ReadBox(*shape, OffsetPosition(closed, center));
                            // Проверяем и конечное положение движущегося объёма.
                            (void)ReadBox(*shape, OffsetPosition(opened, center));
                        }
                        level.targets.emplace(
                            name,
                            LevelTarget{LevelTargetKind::Door, level.doors.size(), entityIndex});
                        placement.objectIndex = level.doors.size();
                        placement.referenceBounds = collider;
                        if (const auto sound = object.find("moveSound"); sound != object.end())
                            placement.sound = EntitySound{
                                ReadString(*sound, "moveSound"), 8.0f, 1.0f, true, true};
                        level.doors.push_back({first,
                                               level.instances.size() - first,
                                               closed,
                                               opened,
                                               seconds,
                                               collider,
                                               entityIndex,
                                               offset});
                        level.entities.push_back({name, InspectionEntityKind::Door, transform});
                    }
                    else if (type == "trigger" || type == "button" || definition)
                    {
                        const auto center = VectorValue(object.at("position"), "position");
                        const bool point = definition && definition->host == EntityHost::Point;
                        auto kind = InspectionEntityKind::Trigger;
                        if (point)
                            kind = InspectionEntityKind::Point;
                        else if (type == "button")
                            kind = InspectionEntityKind::Button;
                        level.entities.push_back({name, kind, Transform{.position = center}});
                        if (!point)
                        {
                            const auto bounds = ReadBox(object, center);
                            placement.referenceBounds = bounds;
                            if (kind == InspectionEntityKind::Button)
                            {
                                placement.objectIndex = level.buttons.size();
                                level.buttons.push_back({bounds, entityIndex});
                            }
                            else
                            {
                                placement.objectIndex = level.triggers.size();
                                level.triggers.push_back(
                                    {.bounds = bounds, .entityIndex = entityIndex});
                            }
                        }
                        if (definition)
                        {
                            ReadEntityClass(object, *definition, placement);
                            if (!definition->inputs.empty())
                                level.targets.emplace(name,
                                                      LevelTarget{LevelTargetKind::Registered,
                                                                  placement.objectIndex,
                                                                  entityIndex});
                        }
                        if (const auto model = object.find("model"); model != object.end())
                            models.Place(*model,
                                         &*level.entities.back().transform,
                                         &placement.animatedModel);
                        if (definition && definition->animation)
                        {
                            if (!placement.animatedModel)
                                throw std::runtime_error(
                                    "Animated prop requires a glTF model with a clip");
                            const auto animation = definition->animation(placement.properties);
                            auto& model = level.animatedModels[*placement.animatedModel];
                            const auto clip = model.FindClip(animation.clip);
                            if (!clip)
                                throw std::runtime_error(
                                    "Missing, ambiguous or empty animation clip: " +
                                    std::string(animation.clip));
                            if (animation.markerSeconds &&
                                (!definition->output ||
                                 *animation.markerSeconds > model.asset->clips[*clip].duration))
                                throw std::runtime_error("Animation event requires an output and a "
                                                         "time within the clip");
                            model.entity = entityIndex;
                            model.clip = clip;
                            model.loop = animation.loop;
                            model.markerSeconds = animation.markerSeconds;
                            if (!animation.alternateClip.empty())
                            {
                                model.alternateClip = model.FindClip(animation.alternateClip);
                                if (!model.alternateClip || model.alternateClip == clip)
                                    throw std::runtime_error("Invalid alternate animation clip: " +
                                                             std::string(animation.alternateClip));
                            }
                            if (animation.alternateMarkerSeconds &&
                                (!definition->output || !model.alternateClip ||
                                 *animation.alternateMarkerSeconds >
                                     model.asset->clips[*model.alternateClip].duration))
                                throw std::runtime_error(
                                    "alternateEventTime must be within the alternate clip");
                            model.alternateMarkerSeconds = animation.alternateMarkerSeconds;
                        }
                    }
                    else if (type == "relay")
                    {
                        level.targets.emplace(name,
                                              LevelTarget{LevelTargetKind::Relay, 0, entityIndex});
                        level.entities.push_back({name, InspectionEntityKind::Relay, {}});
                    }
                    else
                        throw std::runtime_error("Unknown entity type: " + type);

                    placement.instanceCount = level.instances.size() - placement.firstInstance;
                    const auto& entity = level.entities.back();
                    if (entity.transform)
                        placement.reference = *entity.transform;
                    if (const auto edited = object.find("transform"); edited != object.end())
                    {
                        if (!entity.transform)
                            throw std::runtime_error("Entity has no transform");
                        ExpectObject(*edited, "transform");
                        ApplyEntityTransform(
                            level, entityIndex, ReadTransform(*edited, placement.reference));
                        if (type == "spawn")
                        {
                            auto& spawn = spawns.at(name);
                            spawn.position = entity.transform->position;
                            spawn.yaw = entity.transform->yaw;
                            spawn.pitch = entity.transform->pitch;
                        }
                    }
                });

            // К этому моменту известны все имена, включая цели, объявленные ниже отправителя.
            ReadArray(entities,
                      "entities",
                      [&](const Json& object, std::size_t entityIndex)
                      {
                          auto& placement = level.placements[entityIndex];
                          const auto add = [&](std::string_view name)
                          {
                              auto& event =
                                  placement.events.emplace_back(LevelOutputEventData{.name = name});
                              if (const auto field = object.find(std::string(name));
                                  field != object.end())
                              {
                                  event.outputs = ReadOutputs(*field, std::string(name), level);
                                  event.history = {event.outputs, field->is_array()};
                              }
                          };
                          if (placement.entityClass)
                          {
                              if (const auto* name = placement.entityClass->output)
                                  add(name);
                          }
                          else
                              for (const auto name :
                                   LevelOutputEvents(level.entities[entityIndex].kind))
                                  add(name);
                      });
            return spawns;
        }
    } // namespace

    std::optional<std::string_view>
    FindLevelInput(const LoadedLevel& level, LevelTarget target, std::string_view input)
    {
        if (target.kind == LevelTargetKind::Registered)
        {
            const auto inputs = level.placements[target.entityIndex].entityClass->inputs;
            const auto found = std::ranges::find(inputs, input, &EntityInputDefinition::name);
            return found == inputs.end() ? std::nullopt : std::optional{found->name};
        }
        const auto entity = target.kind == LevelTargetKind::Door ? InspectionEntityKind::Door
                                                                 : InspectionEntityKind::Relay;
        for (const auto command : LevelInputs(entity))
            if (input == LevelInputName(command))
                return LevelInputName(command);
        return std::nullopt;
    }

    std::span<const LevelOutput>
    EntityOutputs(const LoadedLevel& level, std::size_t entityIndex, std::string_view name)
    {
        const auto& events = level.placements.at(entityIndex).events;
        const auto event = std::ranges::find(events, name, &LevelOutputEventData::name);
        return event == events.end() ? std::span<const LevelOutput>{} : event->outputs;
    }

    std::optional<std::size_t> LevelAnimatedModel::FindClip(std::string_view name) const
    {
        const auto& clips = asset->clips;
        const auto clip = std::ranges::find(clips, name, &AnimationClip::name);
        if (clip == clips.end() || clip->duration <= 0 ||
            std::ranges::find(std::next(clip), clips.end(), name, &AnimationClip::name) !=
                clips.end())
            return std::nullopt;
        return static_cast<std::size_t>(clip - clips.begin());
    }

    std::optional<float> LevelAnimatedModel::MarkerFor(std::size_t clipIndex) const
    {
        if (clip == clipIndex)
            return markerSeconds;
        return alternateClip == clipIndex ? alternateMarkerSeconds : std::nullopt;
    }

    void ValidateInputParameter(const LoadedLevel& level,
                                LevelTarget target,
                                std::string_view input,
                                std::string_view parameter)
    {
        const auto& placement = level.placements[target.entityIndex];
        bool requiresParameter = false;
        if (target.kind == LevelTargetKind::Registered)
        {
            const auto inputs = placement.entityClass->inputs;
            const auto command = std::ranges::find(inputs, input, &EntityInputDefinition::name);
            requiresParameter = command != inputs.end() && command->requiresParameter;
        }
        if (requiresParameter && (parameter.empty() || parameter.find('\0') != parameter.npos))
            throw std::runtime_error(std::string(input) + " requires a nonempty parameter");
        if (!requiresParameter && !parameter.empty())
            throw std::runtime_error(std::string(input) + " does not accept a parameter");
        if (placement.animatedModel && placement.entityClass && placement.entityClass->animation)
        {
            const auto& model = level.animatedModels[*placement.animatedModel];
            if (input == "SetAnimation" && !model.FindClip(parameter))
                throw std::runtime_error("Missing, ambiguous or empty animation clip: " +
                                         std::string(parameter));
            if (input == "ToggleAnimation" && !model.alternateClip)
                throw std::runtime_error("ToggleAnimation requires alternateClip");
        }
    }

    LoadedLevel LoadLevel(const std::filesystem::path& path,
                          const std::filesystem::path& environmentOverride,
                          const IFileSystem* files,
                          const EntityClassRegistry* classes)
    {
        return LoadLevelDocument(
            ReadWholeFile(path, files), path, environmentOverride, files, classes);
    }

    LoadedLevel LoadLevelDocument(std::span<const std::uint8_t> data,
                                  const std::filesystem::path& path,
                                  const std::filesystem::path& environmentOverride,
                                  const IFileSystem* files,
                                  const EntityClassRegistry* classes)
    {
        const auto utf8 = path.u8string();
        const std::string label(utf8.begin(), utf8.end());
        try
        {
            const auto document = Json::parse(data);
            ExpectObject(document, "level");
            const auto& version = document.at("version");
            if (!version.is_number_integer() || version != 1)
                throw std::runtime_error("unsupported level version, expected 1");

            LoadedLevel level;
            ResourceCache resources(level.assets, files);
            level.directionalLight =
                document.contains("directionalLight")
                    ? ReadDirectionalLight(document.at("directionalLight"))
                    : MakeDirectionalLight({0.0f, 1.0f, 0.0f}, 0.0f, {}, {10.0f, 10.0f, 10.0f});
            level.pointLight = document.contains("pointLight")
                                   ? ReadPointLight(document.at("pointLight"))
                                   : PointLight{{}, 1.0f, {1.0f, 1.0f, 1.0f}, 0.0f};

            std::filesystem::path environment;
            if (document.contains("environment"))
                environment = AssetPath(document.at("environment"), path);
            if (!environmentOverride.empty())
                environment = environmentOverride;
            if (!environment.empty())
                resources.LoadEnvironment(environment);
            ModelPlacements models{level, path, resources};
            ReadArray(document.at("models"),
                      "models",
                      [&](const Json& model, std::size_t) { models.Place(model); });
            const auto spawns = document.contains("entities")
                                    ? ReadEntities(document.at("entities"), models, classes)
                                    : Spawns{};
            level.camera = ReadCamera(document.at("camera"), spawns);
            if (const auto& camera = document.at("camera"); camera.contains("spawn"))
            {
                const auto& name = ReadString(camera.at("spawn"), "camera.spawn");
                const auto& entities = level.entities;
                const auto spawn = std::ranges::find(entities, name, &InspectionEntity::name);
                level.cameraSpawnEntity = static_cast<std::size_t>(spawn - entities.begin());
            }
            if (const auto player = document.find("player"); player != document.end())
                level.player = ReadPlayer(*player);
            if (const auto colliders = document.find("colliders"); colliders != document.end())
            {
                ReadArray(*colliders,
                          "colliders",
                          [&](const Json& box, std::size_t)
                          {
                              ExpectObject(box, "collider");
                              level.colliders.push_back(
                                  ReadBox(box, VectorValue(box.at("position"), "position")));
                          });
            }
            return level;
        }
        catch (const std::runtime_error& error)
        {
            throw std::runtime_error("Cannot load level " + label + ": " + error.what());
        }
        catch (const Json::exception& error)
        {
            throw std::runtime_error("Cannot load level " + label + ": " + error.what());
        }
        catch (const std::invalid_argument& error)
        {
            throw std::runtime_error("Cannot load level " + label + ": " + error.what());
        }
    }

    OrderedJson ApplyLevelEdits(std::span<const std::uint8_t> data,
                                LoadedLevel& level,
                                std::span<const std::size_t> editedTransforms,
                                std::span<const LevelEventAddress> editedIoSources)
    {
        auto document = OrderedJson::parse(data);
        if (document.at("version") != 1)
            throw std::runtime_error("The level format changed on disk");
        if (editedTransforms.empty() && editedIoSources.empty())
            return document;
        auto& entities = document.at("entities");
        if (!entities.is_array())
            throw std::runtime_error("The level format changed on disk");
        constexpr float degrees = 180.0f / std::numbers::pi_v<float>;
        const auto findEntity = [&](std::size_t index) -> OrderedJson&
        {
            const auto& entity = level.entities[index];
            OrderedJson* entry = nullptr;
            for (auto& candidate : entities)
            {
                if (!candidate.is_object() || candidate.value("name", std::string{}) != entity.name)
                    continue;
                const auto* definition = level.placements[index].entityClass;
                const std::string_view type =
                    definition ? definition->type
                               : EntityTypes[static_cast<std::size_t>(entity.kind)];
                if (entry || candidate.value("type", std::string{}) != type)
                    throw std::runtime_error("Entity changed on disk: " + entity.name);
                entry = &candidate;
            }
            if (!entry)
                throw std::runtime_error("Entity is missing on disk: " + entity.name);
            return *entry;
        };

        // Перечитываем файл, чтобы сохранить другие поля и правки в соседних сущностях.
        for (const auto index : editedTransforms)
        {
            const auto& entity = level.entities[index];
            auto& fields = findEntity(index)["transform"];
            if (fields.is_null())
                fields = OrderedJson::object();
            if (!fields.is_object())
                throw std::runtime_error("Invalid transform on disk: " + entity.name);
            const auto& transform = *entity.transform;
            fields["position"] = transform.position;
            fields["yawDegrees"] = transform.yaw * degrees;
            fields["pitchDegrees"] = transform.pitch * degrees;
            if (entity.kind != InspectionEntityKind::Spawn)
                fields["scale"] = transform.scale;
        }
        for (const auto [index, outputEvent] : editedIoSources)
        {
            auto& [eventName, outputs, history] = level.placements[index].events[outputEvent];
            const auto& entity = level.entities[index];
            const std::string name(eventName);
            auto& source = findEntity(index);
            const auto event = source.find(name);
            const bool structural =
                history.saved.size() != outputs.size() ||
                std::ranges::any_of(outputs,
                                    [](const LevelOutput& output) { return !output.savedIndex; });
            const auto changed = [&]
            { return std::runtime_error("Output changed on disk: " + entity.name + "." + name); };
            const auto matches = [&](const OrderedJson& object, const LevelOutput& expected)
            {
                return object.is_object() &&
                       object.value("target", std::string{}) ==
                           level.entities[expected.target.entityIndex].name &&
                       object.value("input", std::string{}) == expected.input &&
                       object.value("delaySeconds", 0.0f) == expected.delaySeconds &&
                       object.value("parameter", std::string{}) == expected.parameter;
            };
            const auto slot = [&](std::size_t position) -> OrderedJson&
            {
                if (event == source.end() || (history.isArray && position >= event->size()))
                    throw changed();
                return history.isArray ? (*event)[position] : *event;
            };
            const auto write = [&](OrderedJson& object, const LevelOutput& output)
            {
                // Цель могла быть переименована после загрузки уровня.
                (void)findEntity(output.target.entityIndex);
                object["target"] = level.entities[output.target.entityIndex].name;
                object["input"] = output.input;
                object["delaySeconds"] = output.delaySeconds;
                if (!output.parameter.empty())
                    object["parameter"] = output.parameter;
                else
                    object.erase("parameter");
            };
            const auto hasChanges = [&](const LevelOutput& output)
            {
                if (!output.savedIndex)
                    return true;
                const auto& original = history.saved[*output.savedIndex];
                return original.target.entityIndex != output.target.entityIndex ||
                       original.input != output.input ||
                       original.delaySeconds != output.delaySeconds ||
                       original.parameter != output.parameter;
            };

            if (!structural && std::ranges::none_of(outputs, hasChanges))
                continue;
            if (history.saved.empty() != (event == source.end()) ||
                (event != source.end() && event->is_array() != history.isArray))
                throw changed();
            if (!structural)
            {
                // При точечной правке сохраняем остальные строки события с диска.
                for (const auto& output : outputs)
                {
                    if (!hasChanges(output))
                        continue;
                    auto& object = slot(*output.savedIndex);
                    if (!matches(object, history.saved[*output.savedIndex]))
                        throw changed();
                    write(object, output);
                }
                continue;
            }

            // При изменении состава проверяем позиции всех исходных строк, прежде чем их сдвигать.
            if (history.isArray && event->size() != history.saved.size())
                throw changed();
            for (std::size_t i = 0; i < history.saved.size(); ++i)
                if (!matches(slot(i), history.saved[i]))
                    throw changed();
            if (outputs.empty())
            {
                source.erase(event);
                continue;
            }
            OrderedJson rows = OrderedJson::array();
            for (const auto& output : outputs)
            {
                auto object = output.savedIndex ? slot(*output.savedIndex) : OrderedJson::object();
                if (hasChanges(output))
                    write(object, output);
                rows.push_back(std::move(object));
            }
            if (history.isArray || rows.size() > 1)
                source[name] = std::move(rows);
            else
                source[name] = std::move(rows.front());
            history.saved.reserve(outputs.size());
        }
        return document;
    }

    std::vector<std::uint8_t> SerializeLevel(const OrderedJson& document)
    {
        const auto output = document.dump(4) + '\n';
        return {output.begin(), output.end()};
    }

    void AcceptLevelIoEdits(LoadedLevel& level, std::span<const LevelEventAddress> editedIoSources)
    {
        for (const auto [index, event] : editedIoSources)
        {
            auto& [name, outputs, history] = level.placements[index].events[event];
            for (std::size_t i = 0; i < outputs.size(); ++i)
                outputs[i].savedIndex = i;
            history.saved.assign(outputs.begin(), outputs.end());
            history.isArray = !outputs.empty() && (history.isArray || outputs.size() > 1);
        }
    }

    namespace
    {
        void RequireAvailableEntityName(const OrderedJson& entities, std::string_view name)
        {
            if (!entities.is_array())
                throw std::runtime_error("entities must be an array");
            if (name.find_first_not_of(" \t\r\n") == std::string_view::npos ||
                name.find('\0') != std::string_view::npos)
                throw std::runtime_error("An entity name is required");
            for (const auto& entity : entities)
                if (entity.value("name", std::string{}) == name)
                    throw std::runtime_error("Duplicate entity name: " + std::string(name));
        }

        OrderedJson::iterator FindDocumentEntity(OrderedJson& entities,
                                                 const InspectionEntity& expected,
                                                 const EntityClass* definition)
        {
            const auto isNamed = [&](const auto& entry)
            { return entry.value("name", std::string{}) == expected.name; };
            const auto entity = std::ranges::find_if(entities, isNamed);
            if (entity == entities.end())
                throw std::runtime_error("Entity is missing: " + expected.name);
            const std::string_view type =
                definition ? definition->type
                           : EntityTypes[static_cast<std::size_t>(expected.kind)];
            if (entity->value("type", std::string{}) != type ||
                std::ranges::any_of(std::next(entity), entities.end(), isNamed))
                throw std::runtime_error("Entity changed on disk: " + expected.name);
            return entity;
        }

        void UpdateOutputTargets(OrderedJson& entities,
                                 std::string_view name,
                                 std::optional<std::string_view> replacement,
                                 const EntityClassRegistry* classes)
        {
            // Меняем только поле цели. При удалении цели убираем строку целиком.
            const auto shouldErase = [&](OrderedJson& output)
            {
                if (!output.is_object() || output.value("target", std::string{}) != name)
                    return false;
                if (!replacement)
                    return true;
                output["target"] = *replacement;
                return false;
            };
            for (auto& source : entities)
            {
                const auto type = source.value("type", std::string{});
                const auto* definition = classes ? classes->Find(type) : nullptr;
                const auto update = [&](std::string_view event)
                {
                    const auto outputs = source.find(std::string(event));
                    if (outputs == source.end())
                        return;
                    if (outputs->is_array())
                    {
                        auto row = outputs->begin();
                        while (row != outputs->end())
                            row = shouldErase(*row) ? outputs->erase(row) : std::next(row);
                        if (!replacement && outputs->empty())
                            source.erase(outputs);
                    }
                    else if (shouldErase(*outputs))
                        source.erase(outputs);
                };
                if (definition)
                {
                    if (definition->output)
                        update(definition->output);
                }
                else if (const auto kind = std::ranges::find(EntityTypes, type);
                         kind != EntityTypes.end())
                    for (const auto event : LevelOutputEvents(
                             static_cast<InspectionEntityKind>(kind - EntityTypes.begin())))
                        update(event);
            }
        }

        void WriteEntityProperties(OrderedJson& entity,
                                   const EntityClass& definition,
                                   std::span<const std::string> properties)
        {
            if (properties.size() != definition.keys.size())
                throw std::runtime_error("Entity property count does not match the class");
            for (std::size_t i = 0; i < properties.size(); ++i)
            {
                const auto& key = definition.keys[i];
                const auto& value = properties[i];
                entity[std::string(key.name)] = ParseEntityProperty<OrderedJson>(key, value);
            }
        }
    } // namespace

    void InsertLevelEntity(OrderedJson& document,
                           const LevelEntityCreation& creation,
                           const EntityClass* definition,
                           std::span<const std::string> properties)
    {
        const auto kind = static_cast<std::size_t>(creation.kind);
        if (!definition && kind >= EntityTypes.size())
            throw std::runtime_error("Unknown entity type");
        if (!document.contains("entities"))
            document["entities"] = OrderedJson::array();
        auto& entities = document.at("entities");
        RequireAvailableEntityName(entities, creation.name);

        const std::string_view type = definition ? definition->type : EntityTypes[kind];
        OrderedJson entity = {{"type", type}, {"name", creation.name}};
        switch (creation.kind)
        {
        case InspectionEntityKind::Spawn:
            entity["position"] = creation.position;
            break;
        case InspectionEntityKind::Point:
            entity["position"] = creation.position;
            if (!creation.modelPath.empty())
                entity["model"] = {{"path", creation.modelPath}};
            break;
        case InspectionEntityKind::Trigger:
        case InspectionEntityKind::Button:
            entity["position"] = creation.position;
            entity["halfExtent"] = creation.kind == InspectionEntityKind::Trigger
                                       ? Vector{0.5f, 0.6f, 0.5f}
                                       : Vector{0.18f, 0.18f, 0.10f};
            if (!creation.modelPath.empty())
                entity["model"] = {{"path", creation.modelPath}};
            break;
        case InspectionEntityKind::Relay:
            break;
        case InspectionEntityKind::Door:
            if (creation.modelPath.empty())
                throw std::runtime_error("A door requires a glTF model path");
            entity["model"] = {{"path", creation.modelPath}, {"position", creation.position}};
            entity["openOffset"] = Vector{0.0f, 2.6f, 0.0f};
            entity["openSeconds"] = 2.4f;
            break;
        }
        if (definition)
            WriteEntityProperties(entity, *definition, properties);
        entities.push_back(std::move(entity));
    }

    void SetLevelEntityProperties(OrderedJson& document,
                                  const InspectionEntity& expected,
                                  const EntityClass& definition,
                                  std::span<const std::string> properties)
    {
        auto& entities = document.at("entities");
        WriteEntityProperties(
            *FindDocumentEntity(entities, expected, &definition), definition, properties);
    }

    void EraseLevelEntity(OrderedJson& document,
                          const InspectionEntity& expected,
                          const EntityClass* definition,
                          const EntityClassRegistry* classes)
    {
        const auto& name = expected.name;
        auto& entities = document.at("entities");
        const auto entity = FindDocumentEntity(entities, expected, definition);

        auto& camera = document.at("camera");
        if (camera.value("spawn", std::string{}) == name)
        {
            // Если камера ссылается на удаляемую точку, сохраняем её итоговую позу прямо в камере.
            auto pose = ReadCameraPose(Json(*entity));
            if (const auto edited = entity->find("transform"); edited != entity->end())
            {
                const auto transform = ReadTransform(
                    Json(*edited),
                    {.position = *pose.position, .yaw = pose.yaw, .pitch = pose.pitch});
                constexpr float turn = 2.0f * std::numbers::pi_v<float>;
                pose.position = transform.position;
                pose.yaw = std::remainder(transform.yaw, turn);
                pose.pitch = std::remainder(transform.pitch, turn);
            }
            pose = ReadCameraPose(Json(camera), pose);
            constexpr float degrees = 180.0f / std::numbers::pi_v<float>;
            camera.erase("spawn");
            camera["position"] = *pose.position;
            if (!camera.contains("yawDegrees"))
                camera["yawDegrees"] = pose.yaw * degrees;
            if (!camera.contains("pitchDegrees"))
                camera["pitchDegrees"] = std::clamp(pose.pitch * degrees, -89.0f, 89.0f);
            if (!camera.contains("orbitDistance"))
                camera["orbitDistance"] = pose.orbitDistance;
        }
        entities.erase(entity);

        UpdateOutputTargets(entities, name, std::nullopt, classes);
    }

    void RenameLevelEntity(OrderedJson& document,
                           const InspectionEntity& expected,
                           std::string_view newName,
                           const EntityClass* definition,
                           const EntityClassRegistry* classes)
    {
        auto& entities = document.at("entities");
        const auto entity = FindDocumentEntity(entities, expected, definition);
        RequireAvailableEntityName(entities, newName);
        entity->at("name") = newName;
        UpdateOutputTargets(entities, expected.name, newName, classes);

        auto& camera = document.at("camera");
        if (camera.value("spawn", std::string{}) == expected.name)
            camera["spawn"] = newName;
    }

    std::string DuplicateLevelEntity(OrderedJson& document,
                                     const InspectionEntity& expected,
                                     const EntityClass* definition)
    {
        auto& entities = document.at("entities");
        const auto source = FindDocumentEntity(entities, expected, definition);
        const auto baseName = expected.name + "_copy";
        auto name = baseName;
        const auto nameIsTaken = [&](const auto& entity)
        { return entity.value("name", std::string{}) == name; };
        for (std::size_t suffix = 2; std::ranges::any_of(entities, nameIsTaken); ++suffix)
            name = baseName + "_" + std::to_string(suffix);

        // Копируем описание целиком, включая трансформацию и исходящие связи с их целями.
        auto copy = *source;
        copy.at("name") = name;
        entities.push_back(std::move(copy));
        return name;
    }
} // namespace Eugenix
