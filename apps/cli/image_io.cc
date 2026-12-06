#include "image_io.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "stb_image.h"

// gif.h defines its functions without `inline`, so it belongs in exactly this one file.
#include "gif.h"

#include <fstream>


static bool ends_with(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

static bool write_ppm(const std::vector<rgb8>& pixels, int width, int height, const std::string& path) {
    std::ofstream out(path, std::ios::binary);
    if (!out)
        return false;

    // Binary PPM (P6): a short text header followed by raw RGB bytes.
    out << "P6\n" << width << ' ' << height << "\n255\n";
    out.write(reinterpret_cast<const char*>(pixels.data()), std::streamsize(pixels.size() * sizeof(rgb8)));
    return bool(out);
}

bool write_image(const framebuffer& fb, const std::string& path, std::string& error) {
    return write_image(fb.to_rgb8(), fb.width(), fb.height(), path, error);
}

bool write_image(const std::vector<rgb8>& pixels, int width, int height, const std::string& path,
                 std::string& error) {
    static_assert(sizeof(rgb8) == 3, "rgb8 must be tightly packed for image writers");

    bool ok;
    if (ends_with(path, ".png")) {
        ok = stbi_write_png(path.c_str(), width, height, 3, pixels.data(), width * 3) != 0;
    } else if (ends_with(path, ".ppm")) {
        ok = write_ppm(pixels, width, height, path);
    } else {
        error = "unsupported output format (use .png or .ppm): " + path;
        return false;
    }

    if (!ok)
        error = "failed to write " + path;
    return ok;
}

bool read_rgb_image(const std::string& path, int& width, int& height, std::vector<uint8_t>& rgb,
                    std::string& error) {
    int channels = 0;
    unsigned char* data = stbi_load(path.c_str(), &width, &height, &channels, 3);
    if (!data) {
        error = "failed to read " + path + ": " + stbi_failure_reason();
        return false;
    }
    rgb.assign(data, data + size_t(width) * size_t(height) * 3);
    stbi_image_free(data);
    return true;
}


struct animated_gif::state {
    GifWriter writer{};
    bool open = false;
};

animated_gif::animated_gif() : s(std::make_unique<state>()) {}

animated_gif::~animated_gif() { close(); }

bool animated_gif::open(const std::string& path, int w, int h, int delay_cs, std::string& error) {
    close();
    width = w;
    height = h;
    delay = delay_cs;
    if (!GifBegin(&s->writer, path.c_str(), uint32_t(w), uint32_t(h), uint32_t(delay_cs))) {
        error = "could not write " + path;
        return false;
    }
    s->open = true;
    return true;
}

bool animated_gif::add(const framebuffer& fb) {
    if (!s->open || fb.width() != width || fb.height() != height)
        return false;
    const std::vector<rgb8> rgb = fb.to_rgb8();
    std::vector<uint8_t> rgba(rgb.size() * 4);
    for (size_t k = 0; k < rgb.size(); k++) {
        rgba[4*k]     = rgb[k].r;
        rgba[4*k + 1] = rgb[k].g;
        rgba[4*k + 2] = rgb[k].b;
        rgba[4*k + 3] = 255;
    }
    return GifWriteFrame(&s->writer, rgba.data(), uint32_t(width), uint32_t(height), uint32_t(delay));
}

bool animated_gif::close() {
    if (!s || !s->open) return true;
    s->open = false;
    return GifEnd(&s->writer);
}
