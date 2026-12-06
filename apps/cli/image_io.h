#ifndef IMAGE_IO_H
#define IMAGE_IO_H

#include "render/framebuffer.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>


// Writes the framebuffer to `path`. The format is chosen by extension: .png or .ppm.
// Returns false (with a message in `error`) if the extension is unknown or the write fails.
bool write_image(const framebuffer& fb, const std::string& path, std::string& error);

// Writes already-converted 8-bit pixels, row by row from the top, in the same formats.
bool write_image(const std::vector<rgb8>& pixels, int width, int height, const std::string& path,
                 std::string& error);

// Reads a PNG as tightly packed 8-bit RGB, rows from the top. Alpha or grey is converted.
bool read_rgb_image(const std::string& path, int& width, int& height, std::vector<uint8_t>& rgb,
                    std::string& error);

// An animated GIF written one frame at a time, looping forever. Each frame gets its own
// 256-colour palette, and only pixels that changed since the last frame are stored.
class animated_gif {
  public:
    animated_gif();
    ~animated_gif();

    // `delay_cs` is the time each frame shows, in hundredths of a second.
    bool open(const std::string& path, int width, int height, int delay_cs, std::string& error);
    bool add(const framebuffer& fb);
    bool close();

  private:
    struct state;
    std::unique_ptr<state> s;
    int width = 0, height = 0, delay = 0;
};

#endif
