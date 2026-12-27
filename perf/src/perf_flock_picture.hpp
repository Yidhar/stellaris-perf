#pragma once
// What a picture needs of the crafts the scene thread has: one entry per kind of craft. Included by perf_flock.cpp.

void DrawResident(Address scene, double dt, Address camera, int view, int frame, int tree) {
    if (g_slots.empty() || !g_newest) return;
    fleet::Carry(g_newest);
    if ((int)g_frames.size() <= tree) g_frames.resize(tree + 1, -1);
    static int aged = -1;
    if (aged != frame) aged = frame, g_aged += dt;
    const unsigned views = At<unsigned>(scene, sdk::rt::FlightScene_views);
    const auto here = [&](const Slot& s) {
        if (!s.entity) return false;
        const Address asset = At<Address>(s.entity);
        const unsigned v = At<unsigned>(s.entity, Entity::views);
        return asset && At<Address>(asset) == scene && (At<unsigned>(s.entity, Entity::trees) & (1u << (tree - 1))) && (!v || (v & views));
    };
    fleet::Look look{};
    memcpy(look.planes, &At<float>(camera, sdk::rt::FlightCamera_planes), 64), memcpy(look.eye, &At<float>(camera, sdk::rt::FlightCamera_position), 12);
    look.view = view, look.main = scene::PlayerCamera((void*)camera);
    bool any = false;
    MeshItem item{};
    item.world.m[3][3] = 1;   // of no size: should anybody else draw it, there is nothing to see
    EngineList& late = At<EngineList>(g_base + sdk::glob::Flight_SolidLists + view * sdk::rt::MeshList_size);
    EngineList& depth = At<EngineList>(g_base + sdk::glob::Mesh_Lists + view * sdk::rt::MeshList_size);
    for (int c = 0; c < (int)g_class_slot.size(); ++c) {
        if (g_class_slot[c] < 0) continue;
        const Slot& s = g_slots[g_class_slot[c]];
        if (!here(s)) continue;
        any = true;
        const Kind& k = g_kinds[s.kind];
        item.mesh = s.mesh;
        for (int l = 0; l < k.lods && l < fleet::kLevels; ++l) {
            item.lod = l, item.pad = (int)fleet::Tag(c, l);
            if (MeshItem* a = Room<MeshItem>(late, 1)) *a = item, ++late.count;
            if (k.early) if (MeshItem* b = Room<MeshItem>(depth, 1)) *b = item, ++depth.count;
        }
    }
    const bool flames = At<uint8_t>(scene, sdk::rt::FlightScene_flames) && g_set_slot >= 0 && here(g_slots[g_set_slot]);
    if (any || flames) fleet::See(look);
    if (!flames) return;
    std::vector<std::pair<int, Address>> proxies;
    if (!exhaust::Promise(view, frame, g_set_count, proxies)) return;
    const Address buckets = At<Address>(g_base + sdk::glob::Flight_Buckets + view * sdk::rt::MeshList_size);
    EngineList& used = At<EngineList>(g_base + sdk::glob::Flight_UsedBuckets + view * sdk::rt::MeshList_size);
    for (const auto& [t, object] : proxies) {
        EngineList& l = At<EngineList>(buckets + ((Address)t << sdk::rt::FlightBucket_shift) + sdk::rt::FlightBucket_list);
        if (!l.count) if (int16_t* u = Room<int16_t>(used, 1)) *u = (int16_t)t, ++used.count;
        if (Address* r = Room<Address>(l, 1)) *r = object, ++l.count;
    }
}
