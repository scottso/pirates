// Compares two 24-bit (or 32-bit) BMP screenshots: maximum channel difference, mean absolute error and the fraction of
// pixels that differ by more than a threshold on any channel. Exits 0 within tolerance, 1 over it, 2 on a bad input.
// Usage: bmpdiff a.bmp b.bmp [--threshold N] [--mean-limit F] [--over-limit PERCENT] [--diff out.bmp] [--amplify N]
//   --mask x,y,w,h ignores a rectangle (repeatable); --luma compares brightness only (for a chroma difference).
//   defaults: threshold 16 (of 255), mean limit 1.0 (of 255), over limit 0.5 (percent of pixels).
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

struct Image {
    int width = 0, height = 0;
    std::vector<uint8_t> rgb;  // top-down, 3 bytes a pixel
};

static bool Load(const char* path, Image* image) {
    FILE* f = fopen(path, "rb");
    if (f == nullptr) {
        fprintf(stderr, "bmpdiff: cannot open %s\n", path);
        return false;
    }
    uint8_t header[54];
    if (fread(header, 1, 54, f) != 54 || header[0] != 'B' || header[1] != 'M') {
        fprintf(stderr, "bmpdiff: %s is not a BMP\n", path);
        fclose(f);
        return false;
    }
    uint32_t offset;
    int32_t width, height;
    uint16_t bits;
    uint32_t compression;
    memcpy(&offset, header + 10, 4);
    memcpy(&width, header + 18, 4);
    memcpy(&height, header + 22, 4);
    memcpy(&bits, header + 28, 2);
    memcpy(&compression, header + 30, 4);
    if ((bits != 24 && bits != 32) || (compression != 0 && compression != 3) || width <= 0 || height == 0) {
        fprintf(stderr, "bmpdiff: %s: only uncompressed 24 and 32 bit BMPs\n", path);
        fclose(f);
        return false;
    }
    bool topDown = height < 0;
    if (topDown) {
        height = -height;
    }
    size_t stride = ((size_t)width * (bits / 8) + 3) / 4 * 4;
    std::vector<uint8_t> row(stride);
    image->width = width;
    image->height = height;
    image->rgb.assign((size_t)width * height * 3, 0);
    fseek(f, (long)offset, SEEK_SET);
    for (int y = 0; y < height; y++) {
        if (fread(row.data(), 1, stride, f) != stride) {
            fprintf(stderr, "bmpdiff: %s is truncated\n", path);
            fclose(f);
            return false;
        }
        int dy = topDown ? y : height - 1 - y;
        for (int x = 0; x < width; x++) {
            const uint8_t* p = row.data() + (size_t)x * (bits / 8);
            uint8_t* q = &image->rgb[((size_t)dy * width + x) * 3];
            q[0] = p[2];
            q[1] = p[1];
            q[2] = p[0];
        }
    }
    fclose(f);
    return true;
}

static bool Save(const char* path, const Image& image) {
    FILE* f = fopen(path, "wb");
    if (f == nullptr) {
        return false;
    }
    size_t stride = ((size_t)image.width * 3 + 3) / 4 * 4;
    uint32_t size = (uint32_t)(54 + stride * image.height);
    uint8_t header[54] = {'B', 'M'};
    uint32_t offset = 54, dib = 40, planesBits = 1 | (24 << 16);
    int32_t w = image.width, h = image.height;
    memcpy(header + 2, &size, 4);
    memcpy(header + 10, &offset, 4);
    memcpy(header + 14, &dib, 4);
    memcpy(header + 18, &w, 4);
    memcpy(header + 22, &h, 4);
    memcpy(header + 26, &planesBits, 4);
    fwrite(header, 1, 54, f);
    std::vector<uint8_t> row(stride, 0);
    for (int y = image.height - 1; y >= 0; y--) {
        for (int x = 0; x < image.width; x++) {
            const uint8_t* p = &image.rgb[((size_t)y * image.width + x) * 3];
            row[x * 3 + 0] = p[2];
            row[x * 3 + 1] = p[1];
            row[x * 3 + 2] = p[0];
        }
        fwrite(row.data(), 1, stride, f);
    }
    fclose(f);
    return true;
}

int main(int argc, char** argv) {
    const char* files[2] = {nullptr, nullptr};
    int count = 0, threshold = 16, amplify = 8;
    double meanLimit = 1.0, overLimit = 0.5;
    const char* diffPath = nullptr;
    bool luma = false;
    std::vector<std::vector<int>> masks;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--threshold" && i + 1 < argc) threshold = atoi(argv[++i]);
        else if (a == "--mean-limit" && i + 1 < argc) meanLimit = atof(argv[++i]);
        else if (a == "--over-limit" && i + 1 < argc) overLimit = atof(argv[++i]);
        else if (a == "--diff" && i + 1 < argc) diffPath = argv[++i];
        else if (a == "--luma") luma = true;
        else if (a == "--mask" && i + 1 < argc) {
            int m[4];
            if (sscanf(argv[++i], "%d,%d,%d,%d", &m[0], &m[1], &m[2], &m[3]) == 4) masks.push_back({m[0], m[1], m[2], m[3]});
        }
        else if (a == "--amplify" && i + 1 < argc) amplify = atoi(argv[++i]);
        else if (count < 2) files[count++] = argv[i];
        else count = 3;
    }
    if (count != 2) {
        fprintf(stderr, "usage: bmpdiff a.bmp b.bmp [--threshold N] [--mean-limit F] [--over-limit PERCENT] "
                        "[--diff out.bmp] [--amplify N]\n");
        return 2;
    }
    Image a, b;
    if (!Load(files[0], &a) || !Load(files[1], &b)) {
        return 2;
    }
    if (a.width != b.width || a.height != b.height) {
        fprintf(stderr, "bmpdiff: sizes differ: %dx%d and %dx%d\n", a.width, a.height, b.width, b.height);
        return 2;
    }
    Image diff;
    if (diffPath != nullptr) {
        diff.width = a.width;
        diff.height = a.height;
        diff.rgb.assign(a.rgb.size(), 0);
    }
    size_t pixels = (size_t)a.width * a.height, over = 0;
    uint64_t sum = 0;
    int maxDelta = 0;
    size_t counted = 0;
    for (size_t i = 0; i < pixels; i++) {
        int worst = 0;
        int px = (int)(i % a.width), py = (int)(i / a.width);
        bool masked = false;
        for (const auto& m : masks) {
            masked = masked || (px >= m[0] && px < m[0] + m[2] && py >= m[1] && py < m[1] + m[3]);
        }
        if (masked) {
            continue;
        }
        counted++;
        int lumaA = (a.rgb[i * 3] * 77 + a.rgb[i * 3 + 1] * 150 + a.rgb[i * 3 + 2] * 29) >> 8;
        int lumaB = (b.rgb[i * 3] * 77 + b.rgb[i * 3 + 1] * 150 + b.rgb[i * 3 + 2] * 29) >> 8;
        for (int c = 0; c < 3; c++) {
            int delta = luma ? abs(lumaA - lumaB) : abs((int)a.rgb[i * 3 + c] - (int)b.rgb[i * 3 + c]);
            sum += delta;
            worst = delta > worst ? delta : worst;
            if (diffPath != nullptr) {
                diff.rgb[i * 3 + c] = (uint8_t)(delta * amplify > 255 ? 255 : delta * amplify);
            }
        }
        maxDelta = worst > maxDelta ? worst : maxDelta;
        if (worst > threshold) {
            over++;
        }
    }
    if (counted == 0) counted = 1;
    double mean = (double)sum / (double)(counted * 3);
    double percent = 100.0 * (double)over / (double)counted;
    printf("max %d  mean %.4f  over(>%d) %.4f%%  (%dx%d)\n", maxDelta, mean, threshold, percent, a.width, a.height);
    if (diffPath != nullptr && !Save(diffPath, diff)) {
        fprintf(stderr, "bmpdiff: cannot write %s\n", diffPath);
    }
    bool ok = mean < meanLimit && percent < overLimit;
    printf("%s\n", ok ? "within tolerance" : "OVER tolerance");
    return ok ? 0 : 1;
}
