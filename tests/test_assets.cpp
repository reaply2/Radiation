#include "model_builder.h"
#include "temp_dir.h"
#include "vfs/image.h"
#include "vfs/model.h"
#include "vfs/pk3_writer.h"
#include "vfs/shader_index.h"
#include "vfs/shader_script.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace spline;

namespace {

std::string tga(int type, int width, int height, int bits, int attributes, const std::string& body) {
    std::string out(18, '\0');
    out[2] = static_cast<char>(type);
    out[12] = static_cast<char>(width), out[14] = static_cast<char>(height), out[16] = static_cast<char>(bits), out[17] = static_cast<char>(attributes);
    return out + body;
}

} // namespace

TEST_CASE("TGA images are read in every form the game uses", "[assets][image]") {
    // Two rows, the lower one first: blue, green / red, white.
    const std::string pixels("\xFF\0\0" "\0\xFF\0" "\0\0\xFF" "\xFF\xFF\xFF", 12);
    const auto plain = decode_image(tga(2, 2, 2, 24, 0, pixels));
    REQUIRE(plain);
    CHECK(plain->rgba == std::vector<std::uint8_t>{255, 0, 0, 255, 255, 255, 255, 255, 0, 0, 255, 255, 0, 255, 0, 255});
    CHECK_FALSE(plain->has_alpha);
    const auto top_down = decode_image(tga(2, 2, 2, 24, 0x20, pixels));
    REQUIRE(top_down);
    CHECK(top_down->rgba[2] == 255); // blue comes first now
    const auto packed = decode_image(tga(10, 3, 1, 32, 8, std::string("\x81\1\2\3\x80" "\0\4\5\6\7", 10)));
    REQUIRE(packed);
    CHECK(packed->rgba == std::vector<std::uint8_t>{3, 2, 1, 128, 3, 2, 1, 128, 6, 5, 4, 7});
    CHECK(packed->has_alpha);
    CHECK(decode_image(tga(3, 1, 1, 8, 0, "\x40"))->rgba == std::vector<std::uint8_t>{64, 64, 64, 255});
}

TEST_CASE("Damaged images give errors", "[assets][image]") {
    CHECK_FALSE(decode_image(""));
    CHECK_FALSE(decode_image("hello, this is not an image at all"));
    CHECK_FALSE(decode_image(tga(2, 0, 4, 24, 0, "abc")));
    CHECK_FALSE(decode_image(tga(2, 100, 100, 24, 0, "abc")));
    CHECK_FALSE(decode_image(tga(10, 100, 100, 24, 0, "\xFF" "abc")));
    CHECK_FALSE(decode_image("\xFF\xD8\xFFgarbage"));
}

TEST_CASE("PNG images round trip and shrink", "[assets][image]") {
    Image image{4, 2, std::vector<std::uint8_t>(32, 200), true};
    const auto again = decode_image(encode_png(image));
    REQUIRE(again);
    CHECK(again->rgba == image.rgba);
    const Image small = shrink(image, 2);
    CHECK(small.width == 2);
    CHECK(small.height == 1);
    CHECK(small.rgba == std::vector<std::uint8_t>(8, 200));
    CHECK(shrink(image, 100).width == 4);
}

TEST_CASE("Shader scripts are understood", "[assets][shader]") {
    const auto script = parse_shader_script(R"(// a comment { with a brace
textures/test/glass
{
	qer_editorimage textures/test/glass_ed.tga
	qer_trans 0.4
	cull disable
	surfaceparm trans
	{
		map $lightmap
		rgbGen identity
	}
	{
		map textures/test/glass.tga
		blendFunc GL_SRC_ALPHA GL_ONE_MINUS_SRC_ALPHA
		alphaFunc GE128
		tcMod scale 2 0.5 // } not a brace
		tcmod SCROLL 0.1 0
	}
}
"textures/test/with space" { surfaceparm nodraw implicitMask - }
textures/test/masked
{
	implicitMask -
}
textures/test/last{
{
	skyparms - 512 -
})");
    REQUIRE(script);
    REQUIRE(script->shaders.size() == 4);
    const ShaderDef& glass = script->shaders[0];
    CHECK(glass.line == 2);
    CHECK(glass.editor_image == "textures/test/glass_ed.tga");
    CHECK(glass.opacity == Catch::Approx(0.4));
    CHECK(glass.two_sided);
    REQUIRE(glass.main_stage());
    CHECK(glass.main_stage()->map == "textures/test/glass.tga");
    CHECK(glass.main_stage()->blend == BlendMode::alpha);
    CHECK(glass.main_stage()->alpha_above == 0.5);
    CHECK(glass.main_stage()->motion.scale[1] == 0.5);
    CHECK(glass.main_stage()->motion.scroll[0] == Catch::Approx(0.1));
    CHECK(glass.text.starts_with("{"));
    CHECK(glass.text.ends_with("}"));
    CHECK(script->shaders[2].main_stage()->map == "-");
    CHECK(script->shaders[2].two_sided);
    CHECK(script->shaders[3].name == "textures/test/last{");
    CHECK(script->shaders[3].sky);
    CHECK_FALSE(parse_shader_script("a\n{\n"));
    CHECK_FALSE(parse_shader_script("}"));
    CHECK_FALSE(parse_shader_script("a { { map x }"));
    CHECK_FALSE(parse_shader_script("{ }"));
    CHECK(parse_shader_script("  // nothing\n")->shaders.empty());
}

TEST_CASE("A stage of one colour makes the picture that colour", "[assets][shader]") {
    const auto script = parse_shader_script("a\n{\ncull none\n{\nmap $whiteimage\nblendfunc filter\nrgbGen const ( 1.0 0.5 0 )\n}\n}\nb\n{\n{\nmap $whiteimage\nblendfunc filter\nrgbGen const ( 9 -1\n}\n}\n");
    REQUIRE(script);
    REQUIRE(script->shaders.size() == 2);
    CHECK(script->shaders[0].tint() == std::array<double, 3>{1, 0.25, 0}); // both sides
    CHECK(script->shaders[1].tint() == std::array<double, 3>{1, 1, 1});
}

TEST_CASE("The right shader definition and image win", "[assets][shader]") {
    TempDir dir;
    dir.write("etmain/scripts/a.shader", "textures/x\n{\n qer_trans 0.1\n}\ntextures/x\n{\n qer_trans 0.2\n}\n");
    dir.write("etmain/scripts/b.shader", "textures/X\n{\n qer_trans 0.3\n}\n");
    dir.write("etmain/scripts/broken.shader", "textures/y\n{\n");
    dir.write("etmain/textures/pic.jpg", "x");
    dir.write("etmain/textures/pic.png", "x");
    GameProfile profile;
    profile.base_path = dir.path();
    const auto vfs = Vfs::mount(profile);
    REQUIRE(vfs);
    const ShaderIndex index = ShaderIndex::build(**vfs, GameKind::etlegacy);
    REQUIRE(index.find("TEXTURES\\x.tga"));
    CHECK(index.find("textures/x")->def.opacity == Catch::Approx(0.3));
    CHECK(index.files()[index.find("textures/x")->file] == "scripts/b.shader");
    CHECK(index.problems().size() == 1);
    CHECK(index.image_file(**vfs, "textures/pic.tga") == "textures/pic.jpg");
    CHECK(index.exists(**vfs, "textures/pic"));
    CHECK_FALSE(index.exists(**vfs, "textures/none"));
}

TEST_CASE("MD3 and MDC models are read", "[assets][model]") {
    for (const bool mdc : {false, true}) {
        const auto model = parse_model(make_model(mdc));
        REQUIRE(model);
        REQUIRE(model->surfaces.size() == 1);
        const auto& surface = model->surfaces[0];
        CHECK(surface.shader == "models/test/plate.tga");
        CHECK(surface.vertices.size() == 4);
        CHECK(surface.indices == std::vector<std::uint32_t>{0, 1, 2, 0, 2, 3});
        CHECK(surface.vertices[2].normal[2] == Catch::Approx(1));
        CHECK(model->bounds.size() == Vec3{32, 32, 0});
        const std::string bytes = make_model(mdc);
        for (std::size_t size = 0; size < bytes.size(); size += 7) CHECK_FALSE(parse_model(std::string_view(bytes).substr(0, size)));
    }
    std::string bad = make_model();
    bad[108 + 108 + 68] = 99; // a corner that does not exist
    CHECK_FALSE(parse_model(bad));
    Model worn = *parse_model(make_model(false, ""));
    CHECK(worn.surfaces[0].name == "plate");
    wear_skin(worn, "tag_x,\r\nother,models/a\r\nPlate, models/test/worn\r\n,,,\n,");
    CHECK(worn.surfaces[0].shader == "models/test/worn");
}
