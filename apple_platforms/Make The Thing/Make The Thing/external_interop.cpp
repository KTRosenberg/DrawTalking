//
//  external_interop.cpp
//  Make The Thing
//
//  Created by Toby Rosenberg on 9/20/26.
//  Copyright © 2026 Toby Rosenberg. All rights reserved.
//

#include "external_interop.hpp"
#include "drawtalk_world.hpp"
#include "stratadraw.h"

#if MTT_PLATFORM == MTT_PLATFORM_TYPE_IOS
#include <sys/utsname.h>
#elif MTT_PLATFORM == MTT_PLATFORM_TYPE_MACOS_DESKTOP
#include <CoreGraphics/CoreGraphics.h>
#endif


namespace mtt {

#if MTT_SUPPORT_EXTERNAL_INTEROP

 
#define MTT_EXTERNAL_INTEROP_WHEN_DEFINING_CONTOUR_MODE__OFFSET_WITH_CAMERA 1
#define MTT_EXTERNAL_INTEROP_WHEN_DEFINING_CONTOUR_MODE__FORCE_CENTERED 2
#define MTT_EXTERNAL_INTEROP_WHEN_DEFINING_CONTOUR_MODE MTT_EXTERNAL_INTEROP_WHEN_DEFINING_CONTOUR_MODE__FORCE_CENTERED

void recompute_bounds_with_drawable_list_offset(mtt::Thing* thing, sd::Renderer* renderer, usize offset, bool should_rescale)
{
    mtt::Representation& rep = *mtt::rep(thing);

    std::vector<std::vector<vec3>>& curves = rep.points;
    
    Collider* collider = rep.colliders.back();

    
    vec3 scale;
    quat orientation;
    vec3 translation;
    vec3 skew;
    vec4 perspective;
    
    m::decompose(rep.model_transform, scale, orientation, translation, skew, perspective);
    
    if (offset == 0) {
        mtt::set_pose_transform(thing, m::mat4_identity());
    } else if (should_rescale) {
        // NOTE: attempting to unscale shape when zoomed-out, may try different approaches to what the scale should be for objects
        vec3 zoom_scale;
        quat unused_orientation;
        vec3 unused_translation;
        vec3 unused_skew;
        vec4 unused_perspective;
        
        DrawTalk_World* world = static_cast<DrawTalk_World*>(mtt_core_ctx()->user_data);
        Camera* cam = &world->cam;
        m::decompose(cam->view_transform, zoom_scale, unused_orientation, unused_translation, unused_skew, unused_perspective);
        
        mtt::set_pose_transform(thing, m::scale(m::mat4_identity(), zoom_scale));
    }
    
    mat4 pose_inv = m::inverse(rep.pose_transform);
    mat4 model_inv = m::inverse(rep.model_transform);

#if defined(__ARM_NEON__)
    float32x4_t vres = vdupq_n_f32(POSITIVE_INFINITY);
    uint32x4_t vsignbit { 0, 0, 0x80000000, 0x80000000 };
    
    for (usize i = offset; i < curves.size(); i += 1) {
        std::vector<vec3>& curve = curves[i];
        usize count = curve.size();
        
        const float32* curve_ptr = m::value_ptr(curve[0]);
        while (count >= 4) {
            float32x4x4_t vpt = vld1q_f32_x4(curve_ptr);
            {
                float32x4_t vpt2 = vcombine_f32(vget_low_f32(vpt.val[0]), vget_low_f32(vpt.val[0]));
                vpt2 = vreinterpretq_f32_u32(veorq_u32(vreinterpretq_u32_f32(vpt2 ), vsignbit));
                vres = vminq_f32(vres, vpt2);
            }
            {
                float32x4_t vpt2 = vcombine_f32(vget_low_f32(vpt.val[1]), vget_low_f32(vpt.val[1]));
                vpt2 = vreinterpretq_f32_u32(veorq_u32(vreinterpretq_u32_f32(vpt2 ), vsignbit));
                vres = vminq_f32(vres, vpt2);
            }
            {
                float32x4_t vpt2 = vcombine_f32(vget_low_f32(vpt.val[2]), vget_low_f32(vpt.val[2]));
                vpt2 = vreinterpretq_f32_u32(veorq_u32(vreinterpretq_u32_f32(vpt2 ), vsignbit));
                vres = vminq_f32(vres, vpt2);
            }
            {
                float32x4_t vpt2 = vcombine_f32(vget_low_f32(vpt.val[3]), vget_low_f32(vpt.val[3]));
                vpt2 = vreinterpretq_f32_u32(veorq_u32(vreinterpretq_u32_f32(vpt2 ), vsignbit));
                vres = vminq_f32(vres, vpt2);
            }
            
            count -= 4;
            curve_ptr += 4 * 4;
        }
                
        while (count != 0) {
            float32x2_t vpt = vld1_f32(curve_ptr);
            float32x4_t vpt2 = vcombine_f32(vpt, vpt);
            vpt2 = vreinterpretq_f32_u32(veorq_u32(vreinterpretq_u32_f32(vpt2), vsignbit));
            vres = vminq_f32(vres, vpt2);
            curve_ptr += 4;
            count -= 1;
        }
    }
    
    vec2 tl = vec2 { vres[0], vres[1] };
    vec2 br = vec2 { -vres[2], -vres[3] };
    
#else
    vec2 tl = {POSITIVE_INFINITY, POSITIVE_INFINITY};
    vec2 br = {NEGATIVE_INFINITY, NEGATIVE_INFINITY};
    
    constexpr const auto curve_increment = (sizeof(vec3) / sizeof(float32));
    
    for (usize i = offset; i < curves.size(); i += 1) {
        std::vector<vec3>& curve = curves[i];
        const float32* curve_ptr = m::value_ptr(curve[0]);
        usize count = curve.size();
        while (count != 0) {
            const auto point = vec3(curve_ptr[0], curve_ptr[1], curve_ptr[2]);
            tl = m::min<vec2>(tl, point);
            br = m::max<vec2>(br, point);
            
            curve_ptr += curve_increment;
            count -= 1;
        }
    }
        
#endif
    
    Collider_remove(collider->system, 0, collider);
    
    {
        auto final_transform = rep.hierarchy_model_transform * m::translate(rep.offset);
        collider->aabb.tl = final_transform * vec4(tl, 0.0f, 1.0f);
        collider->aabb.br = final_transform * vec4(br, 0.0f, 1.0f);
        collider->aabb.half_extent = (br - tl) / 2.0f;
    }
    
    auto adjust_orientation = (rep.forward_dir.x < 0) ? m::inverse(m::toMat4(orientation)) : m::toMat4(orientation);
    
    collider->transform = rep.pose_transform * adjust_orientation * m::scale(Mat4(1.0f), scale);
    
    Box box = calc_transformed_aabb(collider);
    vec3 new_center = vec3((box.tl + box.br) / 2.0, 0.0);

    vec2 old_center = collider->center_anchor;
    collider->center_anchor = new_center;
    
    push_AABBs(collider->system, collider, 1, 0);
    
    vec3 OFF = pose_inv * m::inverse(m::toMat4(orientation)) * vec4((new_center - vec3(old_center, 0.0f)), 1.0f);
    
    rep.model_transform = m::translate(Mat4(1.0f), new_center) * m::toMat4(orientation);
    rep.model_transform_inverse = m::inverse(rep.model_transform);
    rep.hierarchy_model_transform = rep.model_transform;
    
    rep.offset -= OFF;
    
    auto new_xform = rep.model_transform * rep.pose_transform * m::translate(rep.offset);

    for (auto& dr : rep.render_data.drawable_info_list) {
        dr->set_transform(new_xform);
    }
    
    {
        auto old_saved_children = mtt::world(thing)->saved_children;
        if (!mtt::Thing_is_proxy(thing)) {
            mtt::Thing_Proxy_Storage* proxies = mtt::Thing_proxies_try_get(thing);
            if (proxies != nullptr) {
                usize c_idx = 0;
                const usize collider_count = rep.colliders.size();
                for (; c_idx < collider_count; c_idx += 1) {
                    if (collider == rep.colliders[c_idx]) {
                        break;
                    }
                }
                for (auto proxy_id : *proxies) {
                    mtt::Thing* proxy;
                    if (!mtt::Thing_try_get(mtt::world(thing), proxy_id, &proxy)) {
                        continue;
                    }
                    
                    {
                        proxy->world()->saved_children = proxy->child_id_set;
                        mtt::disconnect_parent_from_children(proxy->world(), proxy);
                        
                        auto& proxy_rep = *mtt::rep(proxy);
                        
                        auto* proxy_collider = proxy_rep.colliders[c_idx];
                        auto* proxy_collider_user_data = proxy_collider->user_data;
                        mtt::Collider_copy_into(proxy_collider, collider, proxy_collider_user_data);
                        
                        
                        /*
                        //Collider* c_src = rep.colliders.back();
                        {
                            for (usize i = 0; i < proxy_rep.colliders.size(); i += 1) {
                                mtt::Collider* collider = proxy_rep.colliders[i];
                                
                                mtt::Collider_remove(collider->system, collider->layer, collider);
                                
                                Collider_destroy(collider->system, collider);
                            }
                            proxy_rep.colliders.clear();
                        }
                        
                        for (auto c_it = rep.colliders.begin(); c_it != rep.colliders.end(); ++c_it) {
                            Collider* c_src = *c_it;
                            Collider* c_cpy = Collider_copy(c_src, (void*)proxy->id);
                            
                            proxy_rep.colliders.push_back(c_cpy);
                            
                            Collider_push(c_cpy);
                        }
                        */

                        proxy_rep.offset = rep.offset;
                        
                        if (proxy->saved_parent_thing_id != mtt::Thing_ID_INVALID) {
                            mtt::Thing* parent = nullptr;
                            if (proxy->world()->Thing_try_get(proxy->saved_parent_thing_id, &parent)) {
                                mtt::connect_parent_to_child(proxy->world(), parent, proxy);
                            }
                        }
                        for (auto it = proxy->world()->saved_children.begin(); it != proxy->world()->saved_children.end(); ++it) {
                            mtt::Thing* child = nullptr;
                            if (proxy->world()->Thing_try_get(*it, &child)) {
                                mtt::connect_parent_to_child(proxy->world(), proxy, child);
                            }
                        }
                        proxy->world()->saved_children.clear();
                        
                    }
                }
            }
        } else {
        }
        mtt::world(thing)->saved_children = old_saved_children;
    }
}

mtt::Thing* external_thing_make(MTT_Core* core)
{
    // Create a thing to refer to the external object
    
    DrawTalk_World* world = static_cast<DrawTalk_World*>(core->user_data);
    
    float32 dimension_length = core->viewport.width * 0.125f;
    float32 dimension_half_length = core->viewport.width * 0.125f * 0.5f;
    
    vec2 vp_center = vec2(core->viewport.width, core->viewport.height) * 0.5f;
    vec3 vp_center_world = vec3(transform_point(&world->cam, vp_center), 0.0f);
    
    vec2 canvas_pos_tl = vec2(-dimension_half_length, -dimension_half_length);
    vec2 canvas_pos_tr = vec2(dimension_half_length, -dimension_half_length);
    vec2 canvas_pos_br = vec2(dimension_half_length, dimension_half_length);
    vec2 canvas_pos_bl = vec2(-dimension_half_length, dimension_half_length);
    
    const vec2 bounds[] = {canvas_pos_tl, canvas_pos_tr, canvas_pos_br, canvas_pos_bl, canvas_pos_tl};
    
    mtt::Thing* thing = mtt::Thing_make(&world->mtt_world, mtt::ARCHETYPE_FREEHAND_SKETCH);
    
    auto* noun = dt::noun_lookup("thing");
    dt::vis_word_derive_from(thing, noun);
    // NOTE: enable to block auto-selection for speech commands
    //thing->ecs_entity.add(flecs::Prefab);
    
    Thing_ID new_thing_ID = thing->id;
    MTT_log_debug("External object mapping to DT thing with ID=[%llu]\n", new_thing_ID);
    
    thing->is_visible = true;
    mtt::set_is_active(thing);
    thing->is_root    = true;
    
    thing->is_user_movable = false;
    
    thing->is_user_destructible = false;
    mtt::unset_flag(thing, mtt::THING_FLAG_is_user_erasable);
    
    mtt::Representation& rep = *mtt::rep(thing);
    
    rep.model_transform         = m::mat4_identity();;
    rep.model_transform_inverse = m::mat4_identity();
    rep.pose_transform = m::mat4_identity();
    rep.hierarchy_model_transform = m::mat4_identity();

    {
        std::vector<std::vector<vec3>>* points = &rep.points;
        points->emplace_back();
        auto& radii = rep.radii;
        radii.emplace_back();
        rep.representation_types.push_back(REPRESENTATION_TYPE_CURVE);
        
        std::vector<std::vector<GFX_Attrib_Range>>& color_ranges = rep.colors;
        color_ranges.emplace_back();
        color_ranges.back().emplace_back();
        color_ranges.back().back().color = color::make_with_alpha(dt::pen_color_default_for_color_scheme(mtt::color_scheme()), 0.75f);
        color_ranges.back().back().i_begin = 0;
        color_ranges.back().back().count = 5;
        
        auto pixel_radius = 1.0f / m::max(rep.pose_transform_values.scale.x, rep.pose_transform_values.scale.y);
        
        for (int i = 0; i < 5; i += 1) {
            radii.back().push_back(pixel_radius);
        }
        
        {
            auto& curve = points->back();
            
            for (int i = 0; i < 5; i += 1) {
                curve.push_back(vec3(bounds[i], 0));
            }
        }
        
        rep.colliders.emplace_back(mtt::Collider_make(&world->mtt_world.collision_system, 0));
        
        Collider* collider = rep.colliders.back();
        collider->type = mtt::COLLIDER_TYPE_AABB;
        collider->handler = collision_handler_AABB_default;
        collider->priority = 0;

        collider->aabb.half_extent = (canvas_pos_br - canvas_pos_tl) / 2.0f;
        collider->pivot_anchor_offset = vec3(0.0f);
        collider->user_data = (void*)new_thing_ID;
        
        collider->aabb.tl = bounds[0];
        collider->aabb.br = bounds[2];
        
        push_AABBs(collider->system, collider, 1, 0);
        
        collider->is_inactive = true;

        
        sd::Renderer* renderer = world->mtt_world.renderer;
        
        
        sd::save(renderer);
        
        sd::path_radius(renderer, pixel_radius);
        sd::set_color_rgba_v4(renderer, world->dt.pen.color);

        
        sd::set_render_layer(renderer, LAYER_LABEL_DYNAMIC);
        
        sd::begin_path(renderer);
        {
            auto& curve = points->back();
            auto& colors = color_ranges.back();
            for (usize c = 0; c < colors.size(); c += 1) {
                GFX_Attrib_Range& color_range = colors[c];
                sd::set_color_rgba_v4(renderer, color_range.color);
                
                sd::path_list(renderer,
                              curve.data() + colors[c].i_begin, colors[c].count,
                              radii.back().data() + colors[c].i_begin
                              );
            }
        }
        sd::Drawable_Info* info = sd::end_path(renderer);
        
        mtt::Thing_set_position(thing, vp_center_world);
        
        sd::set_transform(info, rep.model_transform * rep.pose_transform);
        
        info->is_enabled = true;
        info->set_texture_ID(sd::DEFAULT_TEXTURE_ID);
        info->set_texture_sampler_ID(sd::DEFAULT_TEXTURE_SAMPLER_ID);
        sd::Drawable_Info_ref_inc(renderer, info);
        rep.render_data.drawable_info_list.push_back(info);
        
        

        
        sd::restore(renderer);
    }
    
    {
        rep.render_data.set_on_copy([](void* ctx, Render_Data& dst, Render_Data& src, void* args) {
            int64 layer_id = (int64)args;
            
            mtt::Thing* thing = static_cast<mtt::Thing*>(ctx);
            mtt::World* mtt_world = thing->world();
            
            sd::Renderer* renderer = mtt_world->renderer;
            
            sd::save(renderer);
            
            mtt::Rep& rep = *mtt::rep(thing);
            auto* points       = &(rep.points);
            auto& color_ranges = rep.colors;
            
            dst.drawable_info_list.clear();
            
            {
                
                if (layer_id == -1) {
                    for (usize i = 0; i < src.drawable_info_list.size(); i += 1) {
                        auto* info = sd::Drawable_Info_copy(renderer, src.drawable_info_list[i]->layer_id, src.drawable_info_list[i]);
                        sd::Drawable_Info_ref_inc(renderer, info);
                        
                        sd::set_transform(info,rep.hierarchy_model_transform);
                        dst.drawable_info_list.emplace_back(info);
                        dst.drawable_info_list.back()->is_enabled = true;
                    }
                } else {
                    for (usize i = 0; i < src.drawable_info_list.size(); i += 1) {
                        auto* info = sd::Drawable_Info_copy(renderer, layer_id, src.drawable_info_list[i]);
                        sd::Drawable_Info_ref_inc(renderer, info);
                        
                        sd::set_transform(info,rep.hierarchy_model_transform);
                        dst.drawable_info_list.emplace_back(info);
                        dst.drawable_info_list.back()->is_enabled = true;
                    }
                }
            }
            
            
            sd::restore(renderer);
            
        });
        
    }
    
    thing->on_destroy = [](mtt::Thing* thing) {
        mtt::map_erase(dt::DrawTalk::ctx()->scn_ctx.thing_to_on_deselect_drawable, thing->id);
    };
    
    dt::set_event_handler_for_thing_deselected_as_drawable(&world->dt.scn_ctx, thing->id, [](dt::Scene_Context* scn_ctx, mtt::Thing_ID thing_id) -> void {
        MTT_log_info("Deselected the registration placeholder for drawing with id=[%llu]\n", thing_id);
        
        mtt::Thing* thing = nullptr;
        auto* mtt_world = mtt::ctx();
        if (mtt::Thing_try_get(mtt_world, thing_id, &thing)) {
            // this won't update the bounding box curve. Instead, delete the bounding box permanently once more curves added?
            mtt::Rep* rep = mtt::rep(thing);
            
            External_Thing* ext_thing = nullptr;
            auto* external_things = mtt::curr_external_world(mtt_world);
            External_World_external_thing_try_get_from_local_ID(external_things, thing_id, &ext_thing);
            
            auto* drawable_info_list = &rep->render_data.drawable_info_list;
            
            usize prev_drawable_count = ext_thing->prev_drawable_count;
            usize curr_drawable_count = drawable_info_list->size();
            
            if (curr_drawable_count == 1) {
                // only has placeholder collider
                (*drawable_info_list)[0]->is_enabled = true;
                rep->colliders[0]->is_inactive = true;
                recompute_bounds_with_drawable_list_offset(thing, mtt_core_ctx()->renderer, 0, false);
            } else {
                (*drawable_info_list)[0]->is_enabled = false;
                rep->colliders[0]->is_inactive = false;
                recompute_bounds_with_drawable_list_offset(thing, mtt_core_ctx()->renderer, 1, (prev_drawable_count == 0));
            }
            
            ext_thing->prev_drawable_count = curr_drawable_count;
        } else {
            mtt::map_erase(&scn_ctx->thing_to_on_deselect_drawable, thing_id);
        }
    });
    
    return thing;
}

usize pixels_per_inch = 1;
float64 meters_conversion_factor = 1.0;
float64 meters_conversion_factor_inverse = 1.0;
#if MTT_PLATFORM == MTT_PLATFORM_TYPE_MACOS_DESKTOP
float64 meters_conversion_factor_height = 1.0;
float64 meters_conversion_factor_height_inverse = 1.0;
#endif

vec3 offset_vec3_with_view(vec3 original)
{
    vec3 unused_scale;
    quat unused_orientation;
    vec3 translation;
    vec3 unused_skew;
    vec4 unused_perspective;

    DrawTalk_World* world = static_cast<DrawTalk_World*>(mtt_core_ctx()->user_data);
    Camera* cam = &world->cam;
    m::decompose(cam->view_transform, unused_scale, unused_orientation, translation, unused_skew, unused_perspective);

    return original - translation;
}

typedef enum EXTERNAL_COMMAND_TYPE : usize32 {
    EXTERNAL_COMMAND_TYPE_POSITION_CAMERA_RELATIVE = 0,
    EXTERNAL_COMMAND_TYPE_POSITION_FORCE_CENTER = 1,
} EXTERNAL_COMMAND_TYPE;

struct External_Command {
    EXTERNAL_COMMAND_TYPE type = EXTERNAL_COMMAND_TYPE_POSITION_CAMERA_RELATIVE; // use camera offset
    mtt::Thing_ID thing_id = mtt::Thing_ID_INVALID;
    vec3 position_to_set = m::vec3_zero();
};
std::deque<External_Command> cmds = {};

std::string f64_to_str(float64 f)
{
    return std::vformat("{:.20f}", std::make_format_args(f));
}

bool has_just_connected = false;
constexpr const bool VISUALIZE_EXTERNAL_THING = true;

void External_World_setup(MTT_Core* core)
{
# if (0)
    external_thing_make(core);
#endif
    
    // NOTE: handle message from external system
    subscribe_message(DRAWTALK_SERVER_PARALLEL_COMMAND_INDEX_QUICK_COMMAND, "exU:", [](void* ctx, void* data) {
        MTT_Core* core = (MTT_Core*)ctx;
        (void)core;
        mtt::String* msg = (mtt::String*)data;

        cstring as_c_str = msg->c_str();
        
        if (strncmp(as_c_str, "connect", 7) == 0) {
            has_just_connected = true;
            DrawTalk_World* const world = static_cast<DrawTalk_World*>(core->user_data);
            auto* external_things = mtt::curr_external_world(&world->mtt_world);
            
            External_World_connection_established_update(external_things, true);
            
            MTT_log_debug("External connection established: %s\n", as_c_str);
            
            constexpr const float64 METERS_PER_INCH = 0.0254;
            #if MTT_PLATFORM == MTT_PLATFORM_TYPE_IOS
            {
                // from: https://codeberg.org/Clafou/DevicePpi (accessed September 30, 2026)
                mtt::String* devices_json = new mtt::String(R"--({"iPhone14,4":476,
                    "iPhone13,1":476,
                    "iPhone19,2":460,
                    "iPhone19,3":460,
                    "iPhone19,7":460,
                    "iPhone18,5":460,
                    "iPhone18,1":460,
                    "iPhone18,2":460,
                    "iPhone18,3":460,
                    "iPhone18,4":460,
                    "iPhone17,5":460,
                    "iPhone17,3":460,
                    "iPhone17,4":460,
                    "iPhone17,1":460,
                    "iPhone17,2":460,
                    "iPhone15,4":460,
                    "iPhone15,5":460,
                    "iPhone16,1":460,
                    "iPhone16,2":460,
                    "iPhone14,7":460,
                    "iPhone15,2":460,
                    "iPhone15,3":460,
                    "iPhone14,5":460,
                    "iPhone14,2":460,
                    "iPhone13,2":460,
                    "iPhone13,3":460,
                    "iPhone14,8":458,
                    "iPhone14,3":458,
                    "iPhone13,4":458,
                    "iPhone12,3":458,
                    "iPhone12,5":458,
                    "iPhone11,2":458,
                    "iPhone11,4":458,
                    "iPhone11,6":458,
                    "iPhone10,3":458,
                    "iPhone10,6":458,
                    "iPhone10,2":401,
                    "iPhone10,5":401,
                    "iPhone9,2":401,
                    "iPhone9,4":401,
                    "iPhone8,2":401,
                    "iPhone7,1":401,
                    "iPhone12,1":326,
                    "iPhone11,8":326,
                    "iPhone14,6":326,
                    "iPhone12,8":326,
                    "iPhone10,1":326,
                    "iPhone10,4":326,
                    "iPhone9,1":326,
                    "iPhone9,3":326,
                    "iPhone8,1":326,
                    "iPhone7,2":326,
                    "iPhone8,4":326,
                    "iPhone6,1":326,
                    "iPhone6,2":326,
                    "iPhone5,3":326,
                    "iPhone5,4":326,
                    "iPhone5,1":326,
                    "iPhone5,2":326,
                    "iPod9,1":326,
                    "iPod7,1":326,
                    "iPod5,1":326,
                    "iPhone4,1":326,
                    "iPad16,1":326,
                    "iPad16,2":326,
                    "iPad14,1":326,
                    "iPad14,2":326,
                    "iPad11,1":326,
                    "iPad11,2":326,
                    "iPad5,1":326,
                    "iPad5,2":326,
                    "iPad4,7":326,
                    "iPad4,8":326,
                    "iPad4,9":326,
                    "iPad4,4":326,
                    "iPad4,5":326,
                    "iPad4,6":326,
                    "iPad16,8":264,
                    "iPad16,9":264,
                    "iPad16,10":264,
                    "iPad16,11":264,
                    "iPad17,1":264,
                    "iPad17,2":264,
                    "iPad17,3":264,
                    "iPad17,4":264,
                    "iPad15,7":264,
                    "iPad15,8":264,
                    "iPad15,3":264,
                    "iPad15,4":264,
                    "iPad15,5":264,
                    "iPad15,6":264,
                    "iPad14,8":264,
                    "iPad14,9":264,
                    "iPad14,10":264,
                    "iPad14,11":264,
                    "iPad16,3":264,
                    "iPad16,4":264,
                    "iPad16,5":264,
                    "iPad16,6":264,
                    "iPad13,18":264,
                    "iPad13,19":264,
                    "iPad14,3":264,
                    "iPad14,4":264,
                    "iPad14,5":264,
                    "iPad14,6":264,
                    "iPad13,16":264,
                    "iPad13,17":264,
                    "iPad12,1":264,
                    "iPad12,2":264,
                    "iPad13,8":264,
                    "iPad13,9":264,
                    "iPad13,10":264,
                    "iPad13,11":264,
                    "iPad13,4":264,
                    "iPad13,5":264,
                    "iPad13,6":264,
                    "iPad13,7":264,
                    "iPad13,1":264,
                    "iPad13,2":264,
                    "iPad11,6":264,
                    "iPad11,7":264,
                    "iPad8,11":264,
                    "iPad8,12":264,
                    "iPad8,9":264,
                    "iPad8,10":264,
                    "iPad7,11":264,
                    "iPad7,12":264,
                    "iPad11,3":264,
                    "iPad11,4":264,
                    "iPad8,5":264,
                    "iPad8,6":264,
                    "iPad8,7":264,
                    "iPad8,8":264,
                    "iPad8,1":264,
                    "iPad8,2":264,
                    "iPad8,3":264,
                    "iPad8,4":264,
                    "iPad7,5":264,
                    "iPad7,6":264,
                    "iPad7,3":264,
                    "iPad7,4":264,
                    "iPad7,1":264,
                    "iPad7,2":264,
                    "iPad6,11":264,
                    "iPad6,12":264,
                    "iPad6,7":264,
                    "iPad6,8":264,
                    "iPad6,3":264,
                    "iPad6,4":264,
                    "iPad5,3":264,
                    "iPad5,4":264,
                    "iPad4,1":264,
                    "iPad4,2":264,
                    "iPad4,3":264,
                    "iPad3,4":264,
                    "iPad3,5":264,
                    "iPad3,6":264,
                    "iPad3,1":264,
                    "iPad3,2":264,
                    "iPad3,3":264,
                    "iPad2,5":163,
                    "iPad2,6":163,
                    "iPad2,7":163,
                    "iPad2,1":132,
                    "iPad2,2":132,
                    "iPad2,3":132,
                    "iPad2,4":132})--");
                
                usize alloc_size = 8192;
                DynamicJsonDocument doc(alloc_size);
                DeserializationError error = deserializeJson(doc, *devices_json);
                while (error) {
                    if (strcmp(error.c_str(), "NoMemory") != 0) {
                        MTT_error("%s", "JSON deserialization memory issue\n");
                        break;
                    } else {
                        doc.clear();
                    }
                    
                    alloc_size = alloc_size * 2;
                    doc = ArduinoJson::DynamicJsonDocument(alloc_size);
                    error = deserializeJson(doc, *devices_json);
                }
                delete devices_json;
                
                {
                    utsname sys_info;
                    uname(&sys_info);
                    MTT_log_debug("DEVICE NAME: %s\n", sys_info.machine);
                    
                    usize pixels_per_inch_candidate = doc[sys_info.machine].as<usize>();
                    if (pixels_per_inch == 0) {
                        MTT_log_error("%s\n", "ERROR: Couldn't find device ppi");
                    } else {
                        pixels_per_inch = pixels_per_inch_candidate;
                        MTT_log_debug("pixels per inch: %llu\n", pixels_per_inch);
                        
                        meters_conversion_factor = ((float64)((sd::get_native_display_scale() / ((float64)pixels_per_inch)) * METERS_PER_INCH));
                        
                        meters_conversion_factor_inverse = 1.0 / meters_conversion_factor;
                        
                        std::string formatted_scale = f64_to_str(meters_conversion_factor);
                        send_message_drawtalk_server_quick_command(core, "ext", "[\"c\",{\"type\":\"meters_scale_factor\",\"x\":\"" + formatted_scale + "\",\"y\":\"" + formatted_scale + "\"}]");
                    }
                }
            }
            #elif MTT_PLATFORM == MTT_PLATFORM_TYPE_MACOS_DESKTOP
            {
                auto main_display = CGMainDisplayID();
                
                auto vp_W = core->viewport.width;

                CGSize display_size_mm = CGDisplayScreenSize(main_display);
                float64 w_meters = display_size_mm.width / 1000.0;
                
                float64 display_pixel_width = CGDisplayPixelsWide(main_display);
                
                float64 display_pixel_width_w_native_scale = display_pixel_width * sd::get_native_display_scale();
                
                float64 meters_per_pixel_by_width = w_meters / display_pixel_width;
                
                # if 1
                    meters_conversion_factor = meters_per_pixel_by_width;
                    meters_conversion_factor_height = meters_per_pixel_by_width;
                    meters_conversion_factor_inverse = 1.0 / meters_conversion_factor;
                    meters_conversion_factor_height_inverse = 1.0 / meters_conversion_factor_height;
                
                    std::string formatted_scale_x = f64_to_str(meters_conversion_factor);
                    std::string formatted_scale_y = f64_to_str(meters_conversion_factor_height);
                
                    send_message_drawtalk_server_quick_command(core, "ext", "[\"c\",{\"type\":\"meters_scale_factor\",\"x\":\"" + formatted_scale_x + "\",\"y\":\"" + formatted_scale_y + "\"}]");
                #else
                    meters_conversion_factor = w_meters / (core->viewport.width);
                    
                    meters_conversion_factor_inverse = 1.0 / meters_conversion_factor;
                    
                    meters_conversion_factor_height = h_meters / (core->viewport.height);
                    meters_conversion_factor_height_inverse = 1.0 / meters_conversion_factor_height;
                    
                    std::string formatted_scale_x = f64_to_str(meters_conversion_factor);
                    std::string formatted_scale_y = f64_to_str(meters_conversion_factor_height);
                    send_message_drawtalk_server_quick_command(core, "ext", "[\"c\",{\"type\":\"meters_scale_factor\",\"x\":\"" + formatted_scale_x + "\",\"y\":\"" + formatted_scale_y + "\"}]");
                #endif
            }
            #endif
        } else if (strncmp(as_c_str, "object:", 7) == 0) {
            // object:<params>
            cstring cmd = as_c_str + 7;
            
            if (strncmp(cmd, "upd:", 4) == 0) {
                //object:upd:<external-id>:<x,y>
                cstring args_ID = cmd + 4;
                
                char* endptr = nullptr;
                mtt::External_Thing_ID ext_ID = str_to_external_thing_id(args_ID, &endptr, ':');
                if (args_ID != endptr && *endptr == ':') {
                    cstring args_xpos = endptr + 1;
                    
                    endptr = nullptr;
                    float64 xpos =  (float64)strtod(args_xpos, &endptr);
                    if (args_xpos != endptr && *endptr == ',') {
                        cstring args_ypos = endptr + 1;
                        
                        endptr = nullptr;
                        float64 ypos =  (float64)strtod(args_ypos, &endptr);
                        if (args_ypos != endptr && *endptr == '\0') {

#if MTT_PLATFORM == MTT_PLATFORM_TYPE_IOS
                            vec3 external_position = (vec3){(float32)(xpos * meters_conversion_factor_inverse), (float32)(ypos * meters_conversion_factor_inverse), 0.0f};
#elif MTT_PLATFORM == MTT_PLATFORM_TYPE_MACOS_DESKTOP
                            vec3 external_position = (vec3){(float32)(xpos * meters_conversion_factor_inverse), (float32)(ypos * meters_conversion_factor_height_inverse), 0.0f};
#endif
                            
#if (0)
                            m::Vec3_print(external_position);
#endif

                            mtt::World* mtt_world = mtt::ctx();
                            auto* external_things = mtt::curr_external_world(mtt_world);
                            
                            External_Thing* external_thing = nullptr;
                            mtt::Thing* local_mapped_thing = nullptr;
                            if (mtt::External_World_external_thing_try_get_from_external_ID(external_things, ext_ID, &external_thing)) {
                                // update existing
                                
                                local_mapped_thing = mtt::Thing_try_get(mtt_world, external_thing->id);
                                if (local_mapped_thing == nullptr) {
                                    External_World_external_thing_destroy(mtt_world, external_things, ext_ID);
                                } else {
                                    if (dt::thing_selected_drawable(&dt::DrawTalk::ctx()->scn_ctx) != mtt::thing_id(local_mapped_thing)) {
                                        
#if MTT_EXTERNAL_INTEROP_WHEN_DEFINING_CONTOUR_MODE == MTT_EXTERNAL_INTEROP_WHEN_DEFINING_CONTOUR_MODE__OFFSET_WITH_CAMERA
                                        {
                                            if (mtt::rep(local_mapped_thing)->render_data.drawable_info_list.size() == 1) {
                                                // force to be relative to the screen
                                                cmds.push_back({EXTERNAL_COMMAND_TYPE_POSITION_CAMERA_RELATIVE, mtt::thing_id(local_mapped_thing), external_position});
                                            } else {
                                                
                                                mtt::Thing_set_position(local_mapped_thing, external_position);
                                                
                                                for (auto it = cmds.begin(); it != cmds.end();) {
                                                    if (it->thing_id == mtt::thing_id(local_mapped_thing)) {
                                                        it = cmds.erase(it);
                                                    } else {
                                                        ++it;
                                                    }
                                                }
                                            }
                                        }
#elif MTT_EXTERNAL_INTEROP_WHEN_DEFINING_CONTOUR_MODE == MTT_EXTERNAL_INTEROP_WHEN_DEFINING_CONTOUR_MODE__FORCE_CENTERED
                                        {
                                            // TODO: handle what happens if multiple things must be registered (shouldn't all overlap)
                                            
                                            if (mtt::rep(local_mapped_thing)->render_data.drawable_info_list.size() == 1) {
                                                cmds.push_back({EXTERNAL_COMMAND_TYPE_POSITION_FORCE_CENTER, mtt::thing_id(local_mapped_thing)});
                                            } else {
                                                
                                                mtt::Thing_set_position(local_mapped_thing, external_position);
                                                
                                                for (auto it = cmds.begin(); it != cmds.end();) {
                                                    if (it->thing_id == mtt::thing_id(local_mapped_thing)) {
                                                        it = cmds.erase(it);
                                                    } else {
                                                        ++it;
                                                    }
                                                }
                                            }
                                        }
#else
                                        {
                                            mtt::Thing_set_position(local_mapped_thing, external_position);
                                        }
#endif
                                    }
                                    { // force select the new external object if nothing else is selected
                                        DrawTalk_World* const world = static_cast<DrawTalk_World*>(core->user_data);
                                        if (dt::thing_selected_drawable(&world->dt.scn_ctx) == mtt::Thing_ID_INVALID && mtt::rep(local_mapped_thing)->render_data.drawable_info_list.size() == 1) {
                                            mtt::Thing_ID local_id = mtt::thing_id(local_mapped_thing);
                                            dt::set_thing_selected_drawable(&world->dt.scn_ctx, local_id);
                                            
                                            UI_Event event = {};
                                            dt::record_selection(&world->dt, local_id, core->time_milliseconds, core->time_milliseconds, &event);
                                        }
                                    }
                                }
                            } else {
                                // create new
                                
                                local_mapped_thing = external_thing_make(core);
                                
                                External_World_external_thing_set_local_mapping(external_things, mtt::thing_id(local_mapped_thing), ext_ID, &external_thing);
#if MTT_EXTERNAL_INTEROP_WHEN_DEFINING_CONTOUR_MODE == MTT_EXTERNAL_INTEROP_WHEN_DEFINING_CONTOUR_MODE__OFFSET_WITH_CAMERA
                                {
                                    // force to be relative to the screen
                                    external_position = offset_vec3_with_view(external_position);
                                    cmds.push_back({EXTERNAL_COMMAND_TYPE_POSITION_CAMERA_RELATIVE, mtt::thing_id(local_mapped_thing), external_position});
                                }
#elif MTT_EXTERNAL_INTEROP_WHEN_DEFINING_CONTOUR_MODE == MTT_EXTERNAL_INTEROP_WHEN_DEFINING_CONTOUR_MODE__FORCE_CENTERED
                                {
                                    // TODO: handle what happens if multiple things must be registered (shouldn't all overlap)
                                    cmds.push_back({EXTERNAL_COMMAND_TYPE_POSITION_FORCE_CENTER, mtt::thing_id(local_mapped_thing)});
                                }
#else
                                {
                                    mtt::Thing_set_position(local_mapped_thing, external_position);
                                }
#endif
                                { // force select the new external object if nothing else is selected
                                    DrawTalk_World* const world = static_cast<DrawTalk_World*>(core->user_data);
                                    if (dt::thing_selected_drawable(&world->dt.scn_ctx) == mtt::Thing_ID_INVALID) {
                                        mtt::Thing_ID local_id = mtt::thing_id(local_mapped_thing);
                                        dt::set_thing_selected_drawable(&world->dt.scn_ctx, local_id);
                                        
                                        UI_Event event = {};
                                        dt::record_selection(&world->dt, local_id, core->time_milliseconds, core->time_milliseconds, &event);
                                    }
                                }
                                
                            }
                        } else {
                            MTT_log_error("%s\n", "exU upd could not parse ypos");
                        }
                    } else {
                        MTT_log_error("%s\n", "exU upd could not parse xpos");
                    }
                } else {
                    // error case
                    MTT_log_error("%s\n", "exU upd could not parse ID");
                }
                
            } else if (strncmp(cmd, "rem:", 4) == 0) {
                //object:rem:<external-id>
                cstring args = cmd + 4;
                
                char* endptr;
                mtt::External_Thing_ID ext_ID = str_to_external_thing_id(args, &endptr, '\0');
                if (args != endptr && *endptr == '\0') {
                    mtt::World* mtt_world = mtt::ctx();
                    auto* external_things = mtt::curr_external_world(mtt_world);
                    
                    External_World_external_thing_destroy(mtt_world, external_things, ext_ID);
                } else {
                    // error case
                    MTT_log_error("%s\n", "exU rem could not parse ID");
                }
            } else {
                MTT_log_error("%s\n", "exU sub-command not recognized");
            }
            
        }
        
    }, core);
}

void External_World_simulation_update(MTT_Core* core)
{
    (void)core;
}

void External_World_update_v0(MTT_Core* core)
{
    DrawTalk_World* const world = static_cast<DrawTalk_World*>(core->user_data);
    auto* external_things = mtt::curr_external_world(&world->mtt_world);
    
    if (External_World_connection_established(external_things)) {
        
        {
            while (cmds.size() != 0) {
                // one at a time
                auto& cmd = cmds.front();
                
                mtt::Thing* thing = mtt::Thing_try_get(&world->mtt_world, cmd.thing_id);
                if (thing != nullptr) {
#if MTT_EXTERNAL_INTEROP_WHEN_DEFINING_CONTOUR_MODE == MTT_EXTERNAL_INTEROP_WHEN_DEFINING_CONTOUR_MODE__OFFSET_WITH_CAMERA
                    vec3 pos = offset_vec3_with_view(cmd.position_to_set);
                    mtt::Thing_set_position(thing, pos);
#elif MTT_EXTERNAL_INTEROP_WHEN_DEFINING_CONTOUR_MODE == MTT_EXTERNAL_INTEROP_WHEN_DEFINING_CONTOUR_MODE__FORCE_CENTERED
                    {
                        vec3 pos = vec3(
                                        transform_point(
                                                        &world->cam,
                                                        vec2(
                                                             core->viewport.width,
                                                             core->viewport.height) * 0.5f
                                                        ),
                                        0.0f);
                        mtt::Thing_set_position(thing, pos);
                    }
#else
                    vec3 pos = m::vec3_zero();
                    mtt::Thing_set_position(thing, pos);
#endif
                    // progress made
                    break;
                } else {
                    cmds.pop_front();
                }
            }
        }
        
        mtt::Thing_Archetype* arch = nullptr;
        mtt::Thing_Archetype_get(&world->mtt_world, mtt::ARCHETYPE_FREEHAND_SKETCH, &arch);
        mtt::Set<Thing_ID>* arch_instance_ids = &arch->instance_ids;
        external_things->str_buf.clear();
        external_things->str_buf.reserve(external_things->str_buf_size_reserve);
        
        vec3 view_scale = {};
        {
            quat d_orientation;
            vec3 d_translation;
            vec3 d_skew;
            vec4 d_perspective;

            m::decompose(world->cam.view_transform, view_scale, d_orientation, d_translation, d_skew, d_perspective);
        }
        
        
        if (arch_instance_ids->size() > 0) {
            external_things->str_buf += "[\"c\",";
            for (mtt::Thing_ID thing_id : *arch_instance_ids) {
                
                // currently draw all external things (disable later)
                External_Thing* ext_thing = nullptr;
                if ((!VISUALIZE_EXTERNAL_THING) && External_World_external_thing_try_get_from_local_ID(external_things, thing_id, &ext_thing)) {
                    continue;
                }
                
                mtt::Rep* rep = mtt::rep(mtt::Thing_get(&world->mtt_world, thing_id));
                
                
                auto* curves = &rep->points;
                auto* colors = &rep->colors;
                Mat4 mat = (rep->hierarchy_model_transform * (rep->pose_transform * m::translate(rep->offset)));
        
                const usize curve_count = curves->size();
                external_things->str_buf += "{\"type\":\"t_all\",\"id\":" + std::to_string(thing_id) + ",";
                external_things->str_buf += "\"S\":["; // S for strokes
                
                for (usize i = 0; i < curve_count; i += 1) {
                    auto* curve = &((*curves)[i]);
                    const usize curve_size = curve->size();
                    external_things->str_buf += "[";
                    
                    for (usize j = 0; j < curve_size; j += 1) {
                        auto* pt = &((*curve)[j]);
//                      temporarily disable z
//                      external_things->str_buf += "[" + std::to_string(pt->x) + "," + std::to_string(pt->y) + "," + std::to_string(pt->z) + "],";
                        external_things->str_buf += "[" + std::to_string(pt->x) + "," + std::to_string(pt->y) + "],";
                    }
                    external_things->str_buf.pop_back();
                    
                    external_things->str_buf += "],";
                }
                external_things->str_buf.pop_back();
                external_things->str_buf += "],\"C\":[";
                
                // first color range only
                for (usize i = 0; i < curve_count; i += 1) {
                    auto* color_ranges_per_curve = &((*colors)[i]);
                    
                    for (usize j = 0; j < 1/*color_ranges_per_curve->size()*/; j += 1) {
                        auto* color = &(((*color_ranges_per_curve)[j]).color);
                        if ((*color) == color::BLACK) {
                            external_things->str_buf += "[" + std::to_string(color::WHITE.r) + "," + std::to_string(color::WHITE.g) + "," + std::to_string(color::WHITE.b) + "," + std::to_string(color::WHITE.a) + "],";
                        } else {
                            external_things->str_buf += "[" + std::to_string(color->r) + "," + std::to_string(color->g) + "," + std::to_string(color->b) + "," + std::to_string(color->a) + "],";
                        }
                    }
                }
                external_things->str_buf.pop_back();
                external_things->str_buf += "],\"T\":["; // T for transform
                
                {
                    const float* mat_data = m::value_ptr(mat);
                    
                    external_things->str_buf +=
                    std::to_string(mat_data[0]) + "," +
                    std::to_string(mat_data[1]) + "," +
                    std::to_string(mat_data[2]) + "," +
                    std::to_string(mat_data[3]) + "," +
                    std::to_string(mat_data[4]) + "," +
                    std::to_string(mat_data[5]) + "," +
                    std::to_string(mat_data[6]) + "," +
                    std::to_string(mat_data[7]) + "," +
                    std::to_string(mat_data[8]) + "," +
                    std::to_string(mat_data[9]) + "," +
                    std::to_string(mat_data[10]) + "," +
                    std::to_string(mat_data[11]) + "," +
                    std::to_string(mat_data[12]) + "," +
                    std::to_string(mat_data[13]) + "," +
                    std::to_string(mat_data[14]) + "," +
                    std::to_string(mat_data[15]) + "],\"Q\":[";
                }
                {
                    const auto* quad = &rep->colliders[0]->aabb.saved_quad;
                    external_things->str_buf += "[" + std::to_string(quad->tl.x) + "," + std::to_string(quad->tl.y) +  "]," +
                    "[" + std::to_string(quad->bl.x) + "," + std::to_string(quad->bl.y) + "]," +
                    "[" + std::to_string(quad->br.x) + "," + std::to_string(quad->br.y) + "]," +
                    "[" + std::to_string(quad->tr.x) + "," + std::to_string(quad->tr.y) + "]]},";
                }
            }
            external_things->str_buf.pop_back();
            
            external_things->str_buf += "]";
            
            send_message_drawtalk_server_quick_command(core, "ext", external_things->str_buf);
            external_things->str_buf_size_reserve = external_things->str_buf.size() * 2;
        }
        
        
        send_message_drawtalk_server_quick_command(core, "ext", "[\"c\",{\"type\":\"set_view\",\"vp\":[" + std::to_string(core->viewport.width) + "," + std::to_string(core->viewport.height) + "," + std::to_string(core->view_position.x) + "," + std::to_string(core->view_position.y) + "," + std::to_string(view_scale.x) + "]}]");
    }
    
}

void External_World_update_v1(MTT_Core* core)
{
    DrawTalk_World* const world = static_cast<DrawTalk_World*>(core->user_data);
    mtt::World* mtt_world = &world->mtt_world;
    auto* external_things = mtt::curr_external_world(mtt_world);
    
    if (External_World_connection_established(external_things)) {
        
        mtt::Thing_frame_events_debug_log(mtt_world);
                                
        {
            while (cmds.size() != 0) {
                // one at a time
                auto& cmd = cmds.front();
                
                mtt::Thing* thing = mtt::Thing_try_get(&world->mtt_world, cmd.thing_id);
                if (thing != nullptr) {
#if MTT_EXTERNAL_INTEROP_WHEN_DEFINING_CONTOUR_MODE == MTT_EXTERNAL_INTEROP_WHEN_DEFINING_CONTOUR_MODE__OFFSET_WITH_CAMERA
                    vec3 pos = offset_vec3_with_view(cmd.position_to_set);
                    mtt::Thing_set_position(thing, pos);
#elif MTT_EXTERNAL_INTEROP_WHEN_DEFINING_CONTOUR_MODE == MTT_EXTERNAL_INTEROP_WHEN_DEFINING_CONTOUR_MODE__FORCE_CENTERED
                    {
                        vec3 pos = vec3(
                                        transform_point(
                                                        &world->cam,
                                                        vec2(
                                                             core->viewport.width,
                                                             core->viewport.height) * 0.5f
                                                        ),
                                        0.0f);
                        mtt::Thing_set_position(thing, pos);
                    }
#else
                    vec3 pos = m::vec3_zero();
                    mtt::Thing_set_position(thing, pos);
#endif
                    // progress made
                    break;
                } else {
                    cmds.pop_front();
                }
            }
        }
        
        mtt::Thing_Archetype* arch = nullptr;
        mtt::Thing_Archetype_get(mtt_world, mtt::ARCHETYPE_FREEHAND_SKETCH, &arch);
        mtt::Set<Thing_ID>* arch_instance_ids = &arch->instance_ids;
        external_things->str_buf.clear();
        external_things->str_buf.reserve(external_things->str_buf_size_reserve);
        
        vec3 view_scale = {};
        {
            quat d_orientation;
            vec3 d_translation;
            vec3 d_skew;
            vec4 d_perspective;

            m::decompose(world->cam.view_transform, view_scale, d_orientation, d_translation, d_skew, d_perspective);
        }
        
        if (has_just_connected) {
            has_just_connected = false;
            
            if (arch_instance_ids->size() > 0) {
                
                for (mtt::Thing_ID thing_id : *arch_instance_ids) {
                    External_Thing* ext_thing = nullptr;
                    if ((!VISUALIZE_EXTERNAL_THING) && External_World_external_thing_try_get_from_local_ID(external_things, thing_id, &ext_thing)) {
                        continue;
                    }
                    
                    mtt::Thing_frame_event(mtt_world, (mtt::Thing_Frame_Event) {
                        mtt::THING_FRAME_EVENT_MAKE,
                        thing_id
                    });
                }
            }
        }
        
        
        const auto& frame_events = mtt::Thing_frame_events_all();
        
        if (frame_events.size() > 0 || arch_instance_ids->size() > 0) {
            external_things->str_buf += "[";
            
            if (frame_events.size() > 0) {
                for (usize i = 0; i < frame_events.size(); i += 1) {
                    const auto* const event = &frame_events[i];
                    const auto thing_id = event->ID;
                    
                    switch (event->type) {
                    case THING_FRAME_EVENT_MAKE: {
                        MTT_FALLTHROUGH
                    }
                    case THING_FRAME_EVENT_EDIT_REPRESENTATION: {
                        external_things->str_buf += "{\"type\":\"t_base\",\"id\":\"" + std::to_string(thing_id) + "\",";
                        
                        mtt::Rep* const rep = mtt::rep(mtt::Thing_get(mtt_world, thing_id));
                        
                        auto* const curves = &rep->points;
                        auto* const colors = &rep->colors;
                        Mat4 mat = (rep->hierarchy_model_transform * (rep->pose_transform * m::translate(rep->offset)));
                
                        const usize curve_count = curves->size();
                        
                        // strokes
                        external_things->str_buf += "\"strokes\":[";
                        
                        for (usize i = 0; i < curve_count; i += 1) {
                            const auto* const curve = &((*curves)[i]);
                            const usize curve_size = curve->size();
                            external_things->str_buf += "[";
                            
                            for (usize j = 0; j < curve_size; j += 1) {
                                const auto* const pt = &((*curve)[j]);
        //                      temporarily disable z
        //                      external_things->str_buf += "[" + std::to_string(pt->x) + "," + std::to_string(pt->y) + "," + std::to_string(pt->z) + "],";
                                external_things->str_buf += "[" + std::to_string(pt->x) + "," + std::to_string(pt->y) + "],";
                            }
                            external_things->str_buf.pop_back();
                            
                            external_things->str_buf += "],";
                        }
                        external_things->str_buf.pop_back();
                        
                        
                        // colors
                        external_things->str_buf += "],\"colors\":[";
                        
                        // first color range only
                        for (usize i = 0; i < curve_count; i += 1) {
                            const auto* const color_ranges_per_curve = &((*colors)[i]);
                            
                            for (usize j = 0; j < 1/*color_ranges_per_curve->size()*/; j += 1) {
                                const auto* const color = &(((*color_ranges_per_curve)[j]).color);
                                if ((*color) == color::BLACK) {
                                    external_things->str_buf += "[" + std::to_string(color::WHITE.r) + "," + std::to_string(color::WHITE.g) + "," + std::to_string(color::WHITE.b) + "," + std::to_string(color::WHITE.a) + "],";
                                } else {
                                    external_things->str_buf += "[" + std::to_string(color->r) + "," + std::to_string(color->g) + "," + std::to_string(color->b) + "," + std::to_string(color->a) + "],";
                                }
                            }
                        }
                        external_things->str_buf.pop_back();
                        external_things->str_buf += "]},";
                        break;
                    }
                    case THING_FRAME_EVENT_DESTROY: {
                        external_things->str_buf += "{\"type\":\"t_remove\",\"id\":\"" + std::to_string(thing_id) + "\"},";
                        break;
                    }
                    }
                }
            }
            
            
            if (arch_instance_ids->size() > 0) {
                // property updates
                for (mtt::Thing_ID thing_id : *arch_instance_ids) {
                    
                    // currently draw all external things (disable later)
                    External_Thing* ext_thing = nullptr;
                    if ((!VISUALIZE_EXTERNAL_THING) && External_World_external_thing_try_get_from_local_ID(external_things, thing_id, &ext_thing)) {
                        continue;
                    }
                    
                    mtt::Rep* rep = mtt::rep(mtt::Thing_get(&world->mtt_world, thing_id));
                    
                    
                    const auto* const curves = &rep->points;
                    const auto* const colors = &rep->colors;
                    Mat4 mat = (rep->hierarchy_model_transform * (rep->pose_transform * m::translate(rep->offset)));
                    
                    const usize curve_count = curves->size();
                    
                    external_things->str_buf += "{\"type\":\"t_props\",\"id\":\"" + std::to_string(thing_id) + "\",";
                    
                    external_things->str_buf += "\"transform\":[";
                    
                    {
                        const float* const mat_data = m::value_ptr(mat);
                        
                        external_things->str_buf +=
                        std::to_string(mat_data[0]) + "," +
                        std::to_string(mat_data[1]) + "," +
                        std::to_string(mat_data[2]) + "," +
                        std::to_string(mat_data[3]) + "," +
                        std::to_string(mat_data[4]) + "," +
                        std::to_string(mat_data[5]) + "," +
                        std::to_string(mat_data[6]) + "," +
                        std::to_string(mat_data[7]) + "," +
                        std::to_string(mat_data[8]) + "," +
                        std::to_string(mat_data[9]) + "," +
                        std::to_string(mat_data[10]) + "," +
                        std::to_string(mat_data[11]) + "," +
                        std::to_string(mat_data[12]) + "," +
                        std::to_string(mat_data[13]) + "," +
                        std::to_string(mat_data[14]) + "," +
                        std::to_string(mat_data[15]) + "],";
                    }
                    {
                        const auto* const quad = &rep->colliders[0]->aabb.saved_quad;
                        external_things->str_buf += "\"quad\":[[" + std::to_string(quad->tl.x) + "," + std::to_string(quad->tl.y) +  "]," +
                        "[" + std::to_string(quad->bl.x) + "," + std::to_string(quad->bl.y) + "]," +
                        "[" + std::to_string(quad->br.x) + "," + std::to_string(quad->br.y) + "]," +
                        "[" + std::to_string(quad->tr.x) + "," + std::to_string(quad->tr.y) + "]]},";
                    }
                }
            }
            
            if (external_things->str_buf.back() == ',') {
                external_things->str_buf.pop_back();
            }
            
            external_things->str_buf += "]";

            send_message_drawtalk_server_quick_command(core, "ext", external_things->str_buf);
            external_things->str_buf_size_reserve = external_things->str_buf.size() * 2;
        }
        
        
        send_message_drawtalk_server_quick_command(core, "ext", "[\"c\",{\"type\":\"set_view\",\"vp\":[" + std::to_string(core->viewport.width) + "," + std::to_string(core->viewport.height) + "," + std::to_string(core->view_position.x) + "," + std::to_string(core->view_position.y) + "," + std::to_string(view_scale.x) + "]}]");
    }
    
}

#define MTT_EXTERNAL_INTEROP_USE_FORMAT_V0 (0)
void External_World_update(MTT_Core* core)
{
#if MTT_EXTERNAL_INTEROP_USE_FORMAT_V0 == 1
    External_World_update_v0(core);
#else
    External_World_update_v1(core);
#endif
}

void External_World_on_exit(MTT_Core* core)
{
    (void)core;
}

#else

void External_World_setup(MTT_Core* core)
{
    (void)core;
}

void External_World_simulation_update(MTT_Core* core)
{
    (void)core;
}

void External_World_update(MTT_Core* core)
{
    (void)core;
}

void External_World_on_exit(MTT_Core* core)
{
    (void)core;
}

#endif

}

