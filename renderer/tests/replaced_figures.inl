// Crossing the old switching distance must not change the mod's colours.
// The private figure can appear before the first upload to the GS.
void figures(ID3D11Device* device) {
    for (const auto format : {Format::P4, Format::P8}) {
        const Folder folder;
        const auto upload = sent(format, 32, 32, [](auto, auto) { return 1u; });
        Colours colours(format == Format::P4 ? 16 : 256, 0xFF000000u);
        colours[1] = 0xA00000FFu;
        auto other = colours;
        other[8] += 1; // even unused colours count towards the palette name
        auto name = upload.name;
        name.palette = palette_sum(colours);
        folder.put(text_of(name) + ".png", png(64, 64, [](auto, auto) { return 0xFF00FF00u; }));
        folder.put(upload.file(), png(32, 32, [](auto, auto) { return 0xFFFF0000u; }));

        Both b(device, folder.path);
        b.modded->set_slanted(0, true);
        b.palette(other);
        b.texture(format, 5, 5).block = 1; // an index in the private list
        b.state.alpha_test = {Compare::equal, 160, AlphaFail::keep};
        auto image = std::make_shared<SceneryImage>();
        image->figure = true;
        image->width = image->height = 32;
        image->levels = 1;
        image->upload = name.sum;
        image->palette = name.palette;
        image->lowest_alpha = image->top_alpha = 160;
        image->highest_alpha = 255; // only the smaller picture has this
        image->colours.assign(32 * 32, colours[1]);
        image->colours.resize(32 * 32 + 16 * 16, colours[0]);
        constexpr Vertex corners[]{{}, {.x = 512, .s = 1}, {.y = 512, .t = 1}, {.x = 512, .y = 512, .s = 1, .t = 1}};
        constexpr std::uint32_t indices[]{0, 1, 2, 2, 1, 3};
        const Draw figure{Kind::triangles, Path::program, b.state, corners, indices, true, image};
        const auto draw = [&] {
            b.clear();
            b.modded->draw(figure);
            CHECK(b.shown(*b.modded) == b.shown(*b.plain));
            return b.shown(*b.modded, true);
        };
        const auto pending = draw();
        CHECK(b.at(pending, 10, 10) == 0x0000FF);
        b.wait();
        const auto ready = draw();
        CHECK(b.at(ready, 10, 10) == 0x00FF00);

        // A replay can only use the picture shown during the preceding field.
        const auto replay = [&] {
            b.field_ends();
            b.clear();
            auto& copy = b.modded->for_replay();
            copy.draw(figure);
            Screen screen(device, width, height);
            copy.capture({{0, width / 64, Format::C32, 0, 0, width, height}}, screen.view.Get(), {0, 0, width, height});
            return screen.pixels(device);
        };
        CHECK(replay() == ready);
        CHECK(replay() == pending);
        CHECK(draw() == ready);

        b.send(upload);
        b.texture(format, 5, 5);
        const auto live = [&] {
            b.clear();
            b.rect(Kind::triangles, {0, 0, 32, 32, 0, 0, 32, 32});
            return b.shown(*b.modded, true);
        };
        (void)live();
        b.wait();
        CHECK(b.at(live(), 10, 10) == 0xFF0000);
        b.palette(colours);
        CHECK(live() == ready);
    }
}
