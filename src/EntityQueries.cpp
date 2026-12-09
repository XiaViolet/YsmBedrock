#include "EntityQueries.h"
#include "mod/SilentFallback.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace ysm {
static int arrowLifetime(int count) { return std::max(1, 20 * (30 - count)); }
int AttachedArrows::sample(std::int64_t tick, bool alive) {
    if (!alive || tick < lastTick) count = 0;
    lastTick = tick;
    while (count && tick >= expireAt) {
        --count;
        if (count) expireAt += arrowLifetime(count);
    }
    return count;
}
void AttachedArrows::hit(std::int64_t tick) {
    sample(tick);
    if (count == 0) expireAt = tick + arrowLifetime(1);
    if (count < 127) ++count;
}
MolangValue blockQueryResult(std::string_view blockId, std::span<MolangValue const> tags,
    std::function<bool(std::string const&)> const& hasNativeTag, bool requireAll) {
    if (tags.empty()) return std::string(blockId);
    for (auto const& argument : tags) {
        if (!argument.isString()) {
            silentfallback::invalidInput("相对方块标签查询的参数不是字符串");
            return {};
        }
        auto tag = canonicalRegistryId(argument.string());
        if (tag.empty()) {
            silentfallback::invalidInput("相对方块标签查询的标签为空或无法规范化为资源 ID");
            return {};
        }
        bool matches = hasJavaBlockTag(blockId, tag) || (hasNativeTag && hasNativeTag(tag));
        if (matches != requireAll) return requireAll ? 0.0 : 1.0;
    }
    return requireAll ? 1.0 : 0.0;
}

bool EntityQueryInput::isMovingHorizontally() const {
    return walkAnimationSpeed ? std::abs(static_cast<float>(*walkAnimationSpeed)) > 0.05f
        : std::hypot(velocity[0], velocity[2]) * 20 > 0.1;
}

std::string EntityQueryInput::mainAnimation() const {

    if (passenger) return {};
    if (!alive) return "death";
    if (riptide) return "riptide";
    if (sleeping) return "sleep";
    if (swimming) return "swim";
    bool moving = isMovingHorizontally();
    if (crawling) return moving ? "climb" : "climbing";
    if (onClimbable) return velocity[1] > 0 ? "ladder_up" : velocity[1] < 0 ? "ladder_down" : "ladder_stillness";
    if (flying) return "fly";
    if (gliding) return "elytra_fly";
    if (inWater && !onGround) return "swim_stand";
    if (hurt) return "attacked";
    if (!onGround && !inWater) return "jump";
    if (onGround && crouching) return moving ? "sneak" : "sneaking";
    if (onGround && sprinting) return "run";

    bool walking = walkAnimationSpeed ? static_cast<float>(*walkAnimationSpeed) > 0.05f : moving;
    if (onGround && walking) return "walk";
    return "idle";
}
void EntityQueryInput::setHeadAngles(double rawPitch, double interpolatedBodyYaw, double interpolatedHeadYaw) {
    bodyYaw = interpolatedBodyYaw;
    bodyPitch = rawPitch;
    eyePitch = rawPitch;
    headPitch = -rawPitch;
    auto net = std::fmod(interpolatedHeadYaw - interpolatedBodyYaw, 360.0);
    if (net >= 180) net -= 360;
    if (net < -180) net += 360;
    headYaw = -std::clamp(net, -85.0, 85.0);
}
void EntityQueryInput::setBedrockWeather(double rainStrength, double lightningStrength) {

    auto active = [](double strength) { return std::isfinite(strength) ? (strength > 0 ? 1.0 : 0.0) : strength; };
    rainLevel = active(rainStrength);
    thunderLevel = active(lightningStrength);
}

void EntityQueries::bind(MolangContext& context, EntityQueryInput const& input) {
    context.particleOrigin = {input.position, input.yaw, input.bodyYaw, input.player};
    auto finite = [&](double value, char const* field) {
        if (std::isfinite(value)) return value;
        context.diagnose(std::string("Non-finite entity input: ") + field);
        return 0.0;
    };
    auto flag = [&](char const* key, bool value) { context.queries[key] = value ? 1.0 : 0.0; };
    auto number = [&](char const* key, double value) { context.queries[key] = finite(value, key); };
    auto wrap = [](double value) {
        auto result = std::fmod(value, 360.0);
        if (result >= 180) result -= 360;
        if (result < -180) result += 360;
        return result;
    };
    auto yaw = finite(input.yaw, "yaw");

    if (!observed || input.tick < lastTick) yawSpeed = 0;
    else if (input.tick > lastTick) {
        auto ticks = static_cast<long double>(input.tick) - static_cast<long double>(lastTick);
        yawSpeed = finite(static_cast<double>((static_cast<long double>(yaw) - lastYaw) * 20 / ticks), "yaw_speed");
    }
    if (!observed || input.tick != lastTick) {
        observed = true;
        lastTick = input.tick;
        lastYaw = yaw;
    }
    number("query.yaw_speed", input.simulationYawSpeed.value_or(yawSpeed));
    auto x = finite(input.velocity[0], "velocity_x"), y = finite(input.velocity[1], "velocity_y"),
         z = finite(input.velocity[2], "velocity_z");
    auto groundSpeed = finite(input.ownerGroundSpeed.value_or(std::hypot(x, z)*20), "query.ground_speed");
    context.queries["query.ground_speed"] = groundSpeed;
    auto renderTick = finite(input.renderTicks, "render_ticks");
    auto position = input.renderPosition.value_or(input.position);
    for (auto& axis : position) axis = finite(axis, "position");
    context.entityPosition = position;
    if (input.renderPosition && !input.renderingInInventory) {
        auto sampleTick = finite(input.positionSampleTicks.value_or(renderTick), "position_sample_ticks");

        bool earlierPass = input.verticalTickDisplacement && previousRenderPosition
            && input.tick == positionOwnerTick && sampleTick < positionTick;
        if (!earlierPass && (!previousRenderPosition || sampleTick != positionTick)) {
            if (!previousRenderPosition || sampleTick < positionTick) {
                renderDelta = {};
                positionTickDelta = 0;
            } else {
                for (std::size_t axis = 0; axis < renderDelta.size(); ++axis)
                    renderDelta[axis] = finite(position[axis] - (*previousRenderPosition)[axis], "render_position_delta");
                positionTickDelta = finite(sampleTick - positionTick, "render_tick_delta");
            }
            previousRenderPosition = position;
            positionTick = sampleTick;
            positionOwnerTick = input.tick;
        }
    }
    context.positionDelta = input.renderPosition ? renderDelta : std::array{x, y, z};
    auto const& delta = context.positionDelta;
    auto tickSpan = input.renderPosition ? positionTickDelta : 1;
    auto horizontal = std::hypot(delta[0], delta[2]);
    auto trackedSpeed = tickSpan > 0 ? horizontal * 20 / tickSpan : 0;
    number("ysm.ground_speed2", input.renderPosition ? trackedSpeed : groundSpeed);
    number("query.vertical_speed", input.verticalTickDisplacement
        ? *input.verticalTickDisplacement * 20 : tickSpan > 0 ? delta[1] * 20 / tickSpan : 0);
    auto viewYaw = finite(input.viewYaw, "query.eye_target_y_rotation");
    double lateral = 0, forward = 0;
    if(input.playerAxes){
        lateral=(*input.playerAxes)[0];
        forward=(*input.playerAxes)[1];
    }else if (horizontal >= 1.0e-4) {
        constexpr double radians = std::numbers::pi / 180;
        auto motionAngle = std::atan2(delta[2], delta[0]) / radians;
        auto relative = wrap(motionAngle - (90 - wrap(-viewYaw))) * radians;
        lateral = std::sin(relative);
        forward = std::cos(relative);
    }
    number("ysm.input_horizontal", lateral);
    number("ysm.input_vertical", forward);

    number("ysm.xxa", input.living ? input.moveInput[0] : 0);
    number("ysm.yya", input.living ? input.moveInput[1] : 0);
    number("ysm.zza", input.living ? input.moveInput[2] : 0);
    number("ysm.fps", std::max(0.0, std::floor(finite(input.framesPerSecond, "fps"))));
    auto optionalNumber = [&](char const* key, std::optional<double> value) {
        if (value) number(key, *value);
        else context.queries[key] = {};
    };
    number("query.body_y_rotation", wrap(finite(input.bodyYaw, "body_yaw")));
    optionalNumber("query.body_x_rotation", input.living ? input.bodyPitch : std::nullopt);
    number("query.eye_target_y_rotation", viewYaw);
    optionalNumber("query.eye_target_x_rotation", input.eyePitch);
    optionalNumber("query.hurt_time", input.living ? input.hurtTime : std::nullopt);
    optionalNumber("ysm.hurt_time", input.living ? input.hurtTime : std::nullopt);
    optionalNumber("ysm.attack_time", input.living ? input.attackTime : std::nullopt);
    optionalNumber("ysm.air_supply", input.airSupply);
    optionalNumber("ysm.eye_in_water", input.eyeInWater);
    flag("query.is_playing_dead", input.living && !input.alive);
    flag("ysm.is_riptide", input.living && input.riptide);
    flag("ysm.on_ladder", input.living && input.onClimbable);
    number("ysm.delta_movement_length", std::hypot(x, y, z));

    number("query.head_x_rotation", input.headYaw);
    number("query.head_y_rotation", input.headPitch);
    number("ysm.head_pitch", input.headPitch);
    number("ysm.head_yaw", input.headYaw);
    auto roll = input.elytraRotationZ ? *input.elytraRotationZ : input.emulateElytra
        ? elytra.sample(input.renderFrame, input.renderElytraLayer && !input.renderingInInventory,
            input.elytraEquipped, input.gliding, input.crouching, input.velocity) : 0.0f;
    number("ysm.elytra_rot_z", roll);
    static constexpr int directions[]{3, 4, 2, 5};
    auto quadrant = static_cast<int>(std::floor(wrap(yaw) / 90 + 0.5));
    number("query.cardinal_facing_2d", directions[(quadrant % 4 + 4) % 4]);
    number("query.health", input.living ? input.health : 0);
    number("query.max_health", input.living ? input.maxHealth : 0);
    number("ysm.food_level", input.player ? input.foodLevel : 0);
    auto dayTime = finite(input.worldTime, "query.time_stamp");
    number("query.time_stamp", dayTime);
    constexpr int ticksPerDay = 24000, noonOffsetTicks = 6000, moonPhases = 8;

    number("query.time_of_day", std::fmod(static_cast<float>(dayTime + noonOffsetTicks) / ticksPerDay, 1.0f));
    auto phase = std::fmod(std::trunc(dayTime / ticksPerDay), moonPhases);
    number("query.moon_phase", phase < 0 ? phase + moonPhases : phase);
    context.queries["ysm.dimension_name"] = input.dimensionName;
    optionalNumber("ysm.block_light", input.blockLight);
    optionalNumber("ysm.sky_light", input.skyLight);
    number("query.player_level", input.player ? input.playerLevel : 0);
    auto cameraDistance = 0.0;
    if (input.cameraPosition && !input.renderingInInventory) {
        auto const& camera = *input.cameraPosition;
        auto const& feet = input.position;
        cameraDistance = std::hypot(camera[0] - feet[0], camera[1] - feet[1], camera[2] - feet[2]);
    }
    number("query.distance_from_camera", cameraDistance);
    context.cameraRotation = input.renderingInInventory ? std::array<double, 2>{} : input.cameraRotation;
    context.biomeId = input.biomeId;
    context.queries["ysm.hit_target_id"] = input.renderingInInventory ? "" : input.hitTargetId;
    context.queries["ysm.hit_target_type"] = input.renderingInInventory ? "" : input.hitTargetType;
    auto useMaximum = input.usingItem ? std::max(0, input.itemMaxUseTicks) : 0;
    auto useElapsed = std::clamp(input.itemUseTicks, 0, useMaximum);
    number("query.item_in_use_duration", useElapsed / 20.0);
    number("query.item_max_use_duration", useMaximum / 20.0);
    number("query.item_remaining_use_duration", (useMaximum - useElapsed) / 20.0);
    number("query.equipment_count", input.equipmentCount);
    flag("query.is_using_item", input.usingItem);
    flag("query.is_spectator", input.spectator);
    flag("query.is_on_fire", input.onFire);
    flag("query.has_rider", input.hasRider);
    flag("query.is_on_ground", input.onGround);
    flag("query.is_sneaking", input.onGround && input.crouching);
    flag("query.is_jumping", input.player && !input.flying && !input.passenger && !input.onGround && !input.inWater);
    flag("query.is_in_water", input.inWater);
    flag("query.is_in_water_or_rain", input.inWater || input.inRain);
    flag("query.is_riding", input.passenger);
    flag("query.is_swimming", input.swimming);
    flag("query.is_flying", input.flying);
    flag("query.is_gliding", input.gliding);
    flag("query.is_sprinting", input.sprinting);
    flag("query.is_crawling", input.crawling);
    flag("query.is_sleeping", input.sleeping);
    flag("ysm.is_sleep", input.sleeping);
    flag("ysm.is_sneak", input.onGround && input.crouching);
    flag("ysm.is_passenger", input.passenger);
    flag("ysm.is_player", input.player);
    flag("ysm.is_maid", !input.player && input.living && input.entityType == "touhou_little_maid:maid");
    context.queries["ysm.entity_type"] = input.player ? "player" : input.entityType;
    flag("query.is_alive", input.alive);
    flag("query.is_eating", input.living && input.eating);
    flag("ysm.is_fishing", input.player && input.fishing);
    flag("ysm.is_open_air", input.skyVisible && input.blockingHeight <= input.blockY);
    flag("ysm.rendering_in_inventory", input.renderingInInventory);
    number("ysm.arrow_count", input.living && input.alive ? input.arrowCount : 0);
    flag("query.is_first_person", !input.renderingInInventory && input.viewPerspective == 0);
    number("ysm.person_view", input.viewPerspective);
    auto rain = finite(input.rainLevel, "rain_level"), thunder = finite(input.thunderLevel, "thunder_level");
    number("ysm.weather", rain * thunder > 0.9 ? 2 : rain > 0.2 ? 1 : 0);

    auto offset = input.uuidLeast == std::numeric_limits<std::int64_t>::min() ? -8
        : (input.uuidLeast < 0 ? -input.uuidLeast : input.uuidLeast) % 10;
    auto blink = std::fmod(renderTick + offset, 90.0);
    flag("ysm.is_close_eyes", input.living && (input.sleeping || (blink > 85 && blink < 90)));
    number("global.o", 0);
}
}
