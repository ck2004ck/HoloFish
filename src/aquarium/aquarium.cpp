#include "../display_policy.h"
#include "aquarium.h"
#include "growth_animation.h"

#include <math.h>
#include <string.h>
#include <stdlib.h>

#include "../status_bar.h"

namespace aquarium {
namespace {

enum Ink : uint8_t {
    Black, Dust, Glint, DeepWater, Ripples, Crest, Foam, DeepSand, Sand, Pebble,
    DarkLeaf, Green, Mint, DarkKelp, Jade, Lime, DarkCoral, Coral, Pink,
    FaintBubble, BlueBubble, BrightBubble,
    FishBlue, FishPink, FishLime, FishOrange, FishViolet, FishTeal,
    Gold, EyeWhite, EyeShadow, GoldDim, InkCount,
};

constexpr int kLeft = 9;
constexpr int kRight = 231;
constexpr int kTop = 13;
constexpr int kFloor = 220;
constexpr float kMaxDepth = kFloor - kTop;
constexpr float kRestDepth = 181;
constexpr float kStep = 1.0f / 120;
constexpr float kBiteReachSquared = 81;
constexpr float kSwimCycle = 6.2831853f;
#ifdef HOLOFISH_EVENT_DEMO
constexpr float kFirstEventMin = 3.0f;
constexpr float kFirstEventMax = 4.0f;
constexpr float kEventGapMin = 2.0f;
constexpr float kEventGapMax = 3.0f;
#else
constexpr float kFirstEventMin = 120.0f;
constexpr float kFirstEventMax = 300.0f;
constexpr float kEventGapMin = 90.0f;
constexpr float kEventGapMax = 720.0f;
#endif

constexpr uint16_t rgb565(uint32_t rgb) {
    return ((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x07e0) | ((rgb >> 3) & 0x001f);
}

struct Glyph {
    char letter;
    uint8_t row[7];
};

// Each visible mark comes from this small bitmap font, including the sand and surface.
constexpr Glyph kGlyphs[] = {
    {'.', {0, 0, 0, 0, 0, 0, 4}},       {':', {0, 0, 4, 0, 0, 4, 0}},
    {'+', {0, 4, 4, 31, 4, 4, 0}},      {'*', {0, 4, 21, 14, 21, 4, 0}},
    {'-', {0, 0, 0, 31, 0, 0, 0}},     {'_', {0, 0, 0, 0, 0, 0, 31}},
    {'=', {0, 0, 31, 0, 31, 0, 0}},
    {'Y', {17, 17, 10, 4, 4, 4, 4}},   {'X', {17, 17, 10, 4, 10, 17, 17}},
    {'x', {0, 0, 17, 10, 4, 10, 17}},
    {'~', {0, 0, 0, 9, 22, 0, 0}},     {'|', {4, 4, 4, 4, 4, 4, 4}},
    {'/', {1, 1, 2, 4, 8, 16, 16}},    {'\\', {16, 16, 8, 4, 2, 1, 1}},
    {'(', {2, 4, 8, 8, 8, 4, 2}},      {')', {8, 4, 2, 2, 2, 4, 8}},
    {'{', {6, 8, 8, 16, 8, 8, 6}},     {'}', {12, 2, 2, 1, 2, 2, 12}},
    {'[', {14, 8, 8, 8, 8, 8, 14}},    {']', {14, 2, 2, 2, 2, 2, 14}},
    {'<', {1, 2, 4, 8, 4, 2, 1}},     {'>', {16, 8, 4, 2, 4, 8, 16}},
    {'o', {0, 0, 14, 17, 17, 17, 14}}, {'O', {14, 17, 17, 17, 17, 17, 14}},
    {'0', {14, 17, 19, 21, 25, 17, 14}}, {'1', {4, 12, 4, 4, 4, 4, 14}},
    {'2', {14, 17, 1, 2, 4, 8, 31}}, {'3', {30, 1, 1, 14, 1, 1, 30}},
    {'4', {2, 6, 10, 18, 31, 2, 2}}, {'5', {31, 16, 16, 30, 1, 1, 30}},
    {'6', {14, 16, 16, 30, 17, 17, 14}}, {'7', {31, 1, 2, 4, 8, 8, 8}},
    {'8', {14, 17, 17, 14, 17, 17, 14}}, {'9', {14, 17, 17, 15, 1, 1, 14}},
    {'v', {0, 0, 17, 17, 10, 10, 4}},  {'^', {4, 10, 17, 0, 0, 0, 0}},
};

constexpr int kGlyphCount = sizeof(kGlyphs) / sizeof(kGlyphs[0]);

float clamp(float value, float low, float high) {
    return fminf(high, fmaxf(low, value));
}

int rounded(float value) {
    return static_cast<int>(roundf(value));
}

float mix(float a, float b, float fraction) {
    return a + (b - a) * fraction;
}

constexpr float cellWidth(int columns) {
    return static_cast<float>(kRight - kLeft) / columns;
}

template <int Size>
float interpolate(const float (&values)[Size], float position) {
    const float pos = clamp(position, 0, Size - 1);
    const int i = static_cast<int>(pos);
    return i == Size - 1 ? values[i] : mix(values[i], values[i + 1], pos - i);
}

class Canvas {
public:
    explicit Canvas(uint8_t* pixels) : pixels_(pixels) {}

    void clipBelow(const int* surface) { surface_ = surface; }

    void pixel(int x, int y, Ink ink) const {
        if (x >= 0 && x < kWidth && y >= 0 && y < kHeight &&
            (!surface_ || (x >= kLeft && x <= kRight && y >= surface_[x]))) pixels_[y*kWidth+x] = ink;
    }
    void line(int x0, int y0, int x1, int y1, Ink ink) const {
        const int dx = abs(x1-x0), sx = x0<x1?1:-1, dy = -abs(y1-y0), sy = y0<y1?1:-1;
        int error = dx+dy;
        for (;;) { pixel(x0,y0,ink); if(x0==x1&&y0==y1) break;
            int twice=2*error; if(twice>=dy){error+=dy;x0+=sx;} if(twice<=dx){error+=dx;y0+=sy;}
        }
    }

    void glyph(int x, int y, char letter, Ink ink, int scale = 1) const {
        if (letter == ' ') return;
        int i = 0;
        while (i < kGlyphCount && kGlyphs[i].letter != letter) ++i;
        if (i == kGlyphCount) return;

        for (int row = 0; row < 7; ++row) {
            const uint8_t bits = kGlyphs[i].row[row];
            for (int dy = 0; dy < scale; ++dy) {
                const int screenY = y + row * scale + dy;
                if (screenY < 0 || screenY >= kHeight) continue;
                for (int col = 0; col < 5; ++col) {
                    if (!(bits & (16 >> col))) continue;
                    const int screenX = x + col * scale;
                    for (int dx = 0; dx < scale; ++dx) {
                        const int pixelX = screenX + dx;
                        if (pixelX >= 0 && pixelX < kWidth && (!surface_ ||
                            (pixelX >= kLeft && pixelX <= kRight && screenY >= surface_[pixelX]))) {
                            pixels_[screenY * kWidth + pixelX] = ink;
                        }
                    }
                }
            }
        }
    }

    // Fractional nearest-neighbour scaling is used for growth and the clock. Ordinary
    // 1x glyphs retain the cheap original path and exact pixel-art appearance.
    void scaledGlyph(int x, int y, char letter, Ink ink, float scale) const {
        if (fabsf(scale - 1.0f) < 0.001f) { glyph(x, y, letter, ink); return; }
        if (!(scale > 0) || scale > 3.0f || letter == ' ') return;
        int i = 0;
        while (i < kGlyphCount && kGlyphs[i].letter != letter) ++i;
        if (i == kGlyphCount) return;
        const int width = static_cast<int>(ceilf(5 * scale));
        const int height = static_cast<int>(ceilf(7 * scale));
        for (int dy = 0; dy < height; ++dy) {
            const int row = static_cast<int>(dy / scale);
            const int py = y + dy;
            if (row >= 7 || py < 0 || py >= kHeight) continue;
            for (int dx = 0; dx < width; ++dx) {
                const int col = static_cast<int>(dx / scale);
                const int px = x + dx;
                if (col >= 5 || px < 0 || px >= kWidth || !(kGlyphs[i].row[row] & (16 >> col))) continue;
                if (surface_ && (px < kLeft || px > kRight || py < surface_[px])) continue;
                pixels_[py * kWidth + px] = ink;
            }
        }
    }

private:
    uint8_t* pixels_;
    const int* surface_ = nullptr;
};

struct FishFormStyle {
    const char* rows[3];
    uint8_t width;
    char flick;
    uint8_t scale;
    float radius;
    float halfWidth;
    float halfHeight;
    float speedMultiplier;
    float beatMultiplier;
};

struct FishStyle {
    FishFormStyle forms[3];
    float beat;
    float cruisingSpeed;
    float lane;
};

constexpr FishStyle kFishStyles[] = {
    {{
      {{"  ^ ", "Y<o>", "  v "}, 4, '>', 1, 10, 13, 7, 1.18f, 1.16f},
      {{"   ^^  ", "X<==o->", "   vv  "}, 7, '>', 1, 17, 23, 9, 1.00f, 1.00f},
      {{" /^^\\   ", "Y<===o->", " \\__ /  "}, 8, '>', 1, 23, 29, 12, 0.76f, 0.78f}
    }, 10.4f, 24, 78},
    {{
      {{" /\\ ", "X<o>", " \\/ "}, 4, 'x', 1, 10, 14, 8, 1.16f, 1.15f},
      {{"/  /\\ ", "X<((o>", "\\  \\/ "}, 6, 'x', 1, 18, 24, 11, 1.00f, 1.00f},
      {{"/^^ /\\  ", "X<((o)> ", "\\__ \\/  "}, 8, 'x', 1, 25, 31, 14, 0.74f, 0.76f}
    }, 7.0f, 22, 129},
    {{
      {{" ^^ ", "x<o>", " vv "}, 4, '*', 1, 9, 13, 7, 1.20f, 1.18f},
      {{" ^^^  ", "X<+o> ", "  vv  "}, 6, '*', 1, 17, 22, 10, 1.00f, 1.00f},
      {{" /^^\\  ", "X<=+o> ", " \\__ / "}, 7, '*', 1, 23, 28, 13, 0.78f, 0.80f}
    }, 13.0f, 28, 178},
};

constexpr int kFishStyleCount = sizeof(kFishStyles) / sizeof(kFishStyles[0]);

const FishFormStyle& formFor(int index, GrowthStage stage) {
    const int form = stage == GrowthStage::Fry ? 0 : stage == GrowthStage::Juvenile ? 1 : 2;
    return kFishStyles[index % kFishStyleCount].forms[form];
}

struct FishPalette {
    Ink body;
    Ink fins[2];
};

constexpr FishPalette kFishPalettes[] = {
    {FishBlue, {FishTeal, FishPink}}, {FishPink, {FishViolet, FishBlue}},
    {FishLime, {FishOrange, FishTeal}}, {FishOrange, {Gold, FishViolet}},
    {FishViolet, {FishPink, FishOrange}}, {FishTeal, {FishBlue, FishLime}},
};

constexpr int kFishPaletteCount = sizeof(kFishPalettes) / sizeof(kFishPalettes[0]);

struct Plant {
    int x;
    int y;
    int segments;
    float lean;
    float phase;
    Ink stem;
    Ink leaf;
    Ink tip;
};

constexpr Plant kPlants[] = {
    {12, 220, 5, -0.9f, 3.0f, DeepWater, DarkLeaf, Green},
    {27, 225, 11, 1.2f, 1.1f, DarkLeaf, Green, Mint},
    {39, 222, 8, 2.0f, 2.0f, DarkLeaf, Green, Mint},
    {19, 224, 8, -1.6f, 0.2f, DarkKelp, Jade, Lime},
    {53, 218, 5, 2.1f, 2.4f, DarkKelp, Jade, Lime},
    {88, 225, 4, -1.1f, 4.8f, DarkCoral, Coral, Pink},
    {99, 225, 3, 1.4f, 4.0f, DarkCoral, Coral, Pink},
    {162, 219, 4, -1.7f, 2.8f, DeepWater, DarkLeaf, Green},
    {206, 223, 10, 0.9f, 6.1f, DarkLeaf, Green, Mint},
    {191, 223, 5, -1.9f, 5.2f, DarkKelp, Jade, Lime},
    {218, 224, 8, 1.9f, 5.6f, DarkKelp, Jade, Lime},
    {199, 226, 7, -1.1f, 4.6f, DarkLeaf, Green, Mint},
    {230, 223, 4, 0.3f, 3.4f, DeepWater, DarkLeaf, Green},
};

char reflected(char letter) {
    switch (letter) {
        case '/': return '\\';
        case '\\': return '/';
        case '<': return '>';
        case '>': return '<';
        case '(': return ')';
        case ')': return '(';
        case '[': return ']';
        case ']': return '[';
        case '{': return '}';
        case '}': return '{';
        default: return letter;
    }
}

int sandRidge(int x) {
    return rounded(214 + 4 * sinf(x * 0.038f) + 3 * sinf(x * 0.079f));
}

float swimEffort(float vx, float vy) {
    return clamp((fabsf(vx) + 0.5f * fabsf(vy)) / 52, 0, 1);
}

void drawFish(const Canvas& canvas, float x, float y, int facing, int index, float phase,
              float angle, float effort, bool biting, Ink body, Ink fin,
              GrowthStage stage, bool transition, float sizeScale = 1.0f) {
    const FishFormStyle& form = formFor(index, stage);
    const float visualScale = form.scale * sizeScale;
    const float advance = 6 * visualScale;
    const float stroke = sinf(phase);
    const float bob = sinf(phase - 0.9f) * mix(1.4f, 2.8f, effort);
    const float tailSweep = stroke * mix(3.5f, 7.0f, effort);
    const int centerX = rounded(x);
    const int centerY = rounded(y + bob);
    const int tailOffset = rounded(tailSweep);
    const int rearOffset = rounded(tailSweep * 0.38f);
    const float sine = sinf(angle);
    const float cosine = cosf(angle);
    const float glyphHalfWidth = (5 * visualScale - 1) * 0.5f;
    const float glyphHalfHeight = (7 * visualScale - 1) * 0.5f;
    const bool outlined = stage == GrowthStage::SparklingAdult || transition;
    for (int pass = outlined ? 0 : 1; pass < 2; ++pass) {
        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < form.width; ++col) {
                char letter = form.rows[row][col];
                if (letter == ' ') continue;
                const bool tail = row == 1 && col == 0;
                if (tail && stroke > 0.15f) letter = form.flick;
                const int displayCol = facing > 0 ? col : form.width - 1 - col;
                const float dx = displayCol * advance - form.width * advance / 2 + glyphHalfWidth;
                const float dy = (row * 6 - 9) * visualScale + glyphHalfHeight +
                    (col == 0 ? tailOffset : col == 1 ? rearOffset : 0);
                const int glyphX = centerX + rounded(dx * cosine - dy * sine - glyphHalfWidth);
                const int glyphY = centerY + rounded(dx * sine + dy * cosine - glyphHalfHeight);
                const char shown = facing > 0 ? letter : reflected(letter);
                if (pass == 0) {
                    const Ink glow = transition ? Glint : BrightBubble;
                    canvas.scaledGlyph(glyphX - 1, glyphY, shown, glow, visualScale);
                    canvas.scaledGlyph(glyphX + 1, glyphY, shown, glow, visualScale);
                    canvas.scaledGlyph(glyphX, glyphY - 1, shown, glow, visualScale);
                    canvas.scaledGlyph(glyphX, glyphY + 1, shown, glow, visualScale);
                } else if (letter == 'o') {
                    const char eye = biting ? 'O' : 'o';
                    canvas.scaledGlyph(glyphX + 1, glyphY + 1, eye, EyeShadow, visualScale);
                    canvas.scaledGlyph(glyphX, glyphY, eye, EyeWhite, visualScale);
                } else {
                    const Ink ink = row != 1 || tail || letter == '|' ? fin : body;
                    canvas.scaledGlyph(glyphX, glyphY, shown, ink, visualScale);
                }
            }
        }
    }
}

void drawCreature(const Canvas& canvas, float x, float y, int facing, int index, float phase,
                  float angle, float effort, bool biting, Ink body, Ink fin,
                  GrowthStage stage, bool transition, Species species, float sizeScale=1.0f) {
    if (species == Species::Fish) { drawFish(canvas,x,y,facing,index,phase,angle,effort,biting,body,fin,stage,transition,sizeScale); return; }
    const auto& form=formFor(index,stage);
    const float speciesScale=stage==GrowthStage::Fry?0.70f:stage==GrowthStage::Juvenile?1.0f:1.28f;
    const float scale=speciesScale*sizeScale;
    // Pixel-native silhouettes stay upright for jellyfish/seahorses; no rotated fish glyphs.
    auto pixel=[&](float dx,float dy,Ink ink) {
        const int left=rounded(x+dx*scale), top=rounded(y+dy*scale);
        const int right=fmaxf(left,rounded(x+(dx+1)*scale)-1), bottom=fmaxf(top,rounded(y+(dy+1)*scale)-1);
        for(int py=top;py<=bottom;++py)for(int px=left;px<=right;++px)canvas.pixel(px,py,ink);
    };
    auto line=[&](float ax,float ay,float bx,float by,Ink ink) { canvas.line(rounded(x+ax*scale),rounded(y+ay*scale),rounded(x+bx*scale),rounded(y+by*scale),ink); };
    const float pulse=sinf(phase);
    const float mouth=species==Species::Seahorse?12.f:9.f;
    if (species == Species::Jellyfish) {
        const float rx=10+pulse*1.2f, ry=7-pulse;
        for(int yy=-8;yy<=3;++yy) for(int xx=-12;xx<=12;++xx) {
            float v=xx*xx/(rx*rx)+(yy+1)*(yy+1)/(ry*ry);
            if(v<=1)pixel(xx,yy,v>0.72f?fin:body);
        }
        line(-7,-4,-3,-6,Glint);
        for(int t=0;t<5;++t) for(int j=0;j<5;++j) {
            float a=t*4-8+sinf(phase+j*.7f+t)*1.6f;
            float b=t*4-8+sinf(phase+(j+1)*.7f+t)*1.6f;
            line(a,3+j*2,b,5+j*2,t%2?fin:body);
        }
        pixel(-4,-1,EyeShadow);pixel(4,-1,EyeShadow);
        line(facing*7,1,facing*mouth,0,fin);
    } else if (species == Species::Seahorse) {
        // Tall curled body, protruding snout, crown, dorsal fin and a spiral tail.
        for(int yy=-9;yy<=5;++yy) for(int xx=-4;xx<=4;++xx)
            if(xx*xx/16.f+yy*yy/100.f<=1)pixel(facing*(xx-1),yy,xx<-1?fin:body);
        for(int yy=-7;yy<=-1;++yy)line(-facing*2,yy,facing*6,yy,body);
        line(facing*5,-2,facing*mouth,0,body);line(facing*5,-1,facing*mouth,0,fin);
        line(-facing*3,1,-facing*(7+fabsf(pulse)*2),-2,fin);
        line(-facing*2,-9,-facing*3,-12,fin);line(0,-9,facing*2,-12,fin);
        for(int j=0;j<18;++j){float a=j*.35f;float rr=5*(1-j/23.f);
            float b=(j+1)*.35f,rr2=5*(1-(j+1)/23.f);
            line(facing*(rr*cosf(a)-1),7+rr*sinf(a),facing*(rr2*cosf(b)-1),7+rr2*sinf(b),body);}
        pixel(facing*3,-5,EyeWhite);pixel(facing*4,-5,EyeShadow);
    } else {
        for(int yy=-9;yy<=3;++yy)for(int xx=-10;xx<=10;++xx)
            if(xx*xx/81.f+(yy+2)*(yy+2)/64.f<=1)pixel(xx,yy,yy>0?fin:body);
        for(int t=0;t<8;++t){float root=(t-3.5f)*2;
            for(int j=0;j<4;++j){float a=root+(t-3.5f)*j*.45f+sinf(phase+j*.9f+t)*1.4f;
                float b=root+(t-3.5f)*(j+1)*.45f+sinf(phase+(j+1)*.9f+t)*1.4f;
                line(a,2+j*2,b,4+j*2,t%2?fin:body);}}
        pixel(-4,-2,EyeWhite);pixel(4,-2,EyeWhite);pixel(-3,-2,EyeShadow);pixel(5,-2,EyeShadow);
        line(facing*7,0,facing*mouth,0,fin);
    }
    pixel(facing*mouth,0,biting?Glint:Pink);
    if(stage==GrowthStage::SparklingAdult||transition) {
        canvas.glyph(rounded(x+12*scale),rounded(y-11*scale),'+',transition?Glint:Gold);
        canvas.glyph(rounded(x-15*scale),rounded(y+2*scale),'.',BrightBubble);
    }
}


void drawPlant(const Canvas& canvas, const Plant& plant, float time, float angle, float current) {
    const float leanX = 7 * sinf(angle);
    const float riseY = 7 * cosf(angle);
    int lastX = plant.x;
    for (int segment = 0; segment < plant.segments; ++segment) {
        const float height = static_cast<float>(segment) / (plant.segments - 1);
        const float sway = sinf(time * 1.6f + plant.phase - height * 2) * 4.0f + current * height;
        const int x = plant.x + rounded((plant.lean + leanX) * segment + sway * height * height);
        const int y = plant.y - rounded(segment * riseY);
        const int dx = x - lastX;
        const char stem = dx >= 2 ? '/' : dx <= -2 ? '\\' : '|';
        canvas.glyph(x - 2, y - 7, stem, segment + 1 == plant.segments ? plant.tip : plant.stem);
        if (segment > 0 && segment % 2 == 1) {
            canvas.glyph(x - 8, y - 10, '(', plant.leaf);
            canvas.glyph(x + 3, y - 13, ')', plant.leaf);
            if (segment + 2 < plant.segments) {
                canvas.glyph(x - 12, y - 14, '/', plant.tip);
                canvas.glyph(x + 7, y - 18, '^', plant.tip);
            }
        }
        lastX = x;
    }
}

uint32_t scatter(uint32_t value) {
    value = (value ^ (value >> 16)) * 0x7feb352dU;
    return value ^ (value >> 15);
}

}  // namespace

const uint16_t kPalette[] = {
    rgb565(0x000000), rgb565(0x09303B), rgb565(0x195263),
    rgb565(0x104050), rgb565(0x197D88), rgb565(0x41DAD5), rgb565(0x9DFFF1),
    rgb565(0x252434), rgb565(0x5F555F), rgb565(0xA1867E),
    rgb565(0x277445), rgb565(0x38C579), rgb565(0xA0F5AF),
    rgb565(0x407233), rgb565(0x7BB741), rgb565(0xBAEA63),
    rgb565(0x793748), rgb565(0xCF6475), rgb565(0xFFABB5),
    rgb565(0x215566), rgb565(0x428DA6), rgb565(0x80CDD7),
    rgb565(0x339CFF), rgb565(0xF35FBA), rgb565(0xBBE450), rgb565(0xFF7738),
    rgb565(0xB37AFF), rgb565(0x15DDDC), rgb565(0xFFC463), rgb565(0xFFFFFF),
    rgb565(0x0C1420), rgb565(0xA87742),
};

static_assert(kPaletteSize == InkCount, "Each ink needs a color");

bool MotionInput::sample(float seconds, Acceleration acceleration) {
    if (!isfinite(seconds) || !isfinite(acceleration.x) || !isfinite(acceleration.y) ||
        !isfinite(acceleration.z)) return false;
    const float dt = clamp(seconds, 0, 0.2f);
    const Acceleration delta = {
        acceleration.x - previous_.x, acceleration.y - previous_.y, acceleration.z - previous_.z,
    };
    previous_ = acceleration;
    const float magnitude = sqrtf(acceleration.x * acceleration.x + acceleration.y * acceleration.y +
        acceleration.z * acceleration.z);
    const float deltaSquared = delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
    if (magnitude > 0.74f && magnitude < 1.26f && deltaSquared < 0.29f * 0.29f) {
        const auto scale = [](float axis) {
            constexpr float deadZone = 0.035f;
            constexpr float fullScale = 0.46f;
            return copysignf(clamp((fabsf(axis) - deadZone) / (fullScale - deadZone), 0, 1), axis);
        };
        constexpr float radians = 0.01745329252f;
        // Use the horizontal sign confirmed through the v1.1 prism, independent of the AIO menu gestures.
        tilt_ = {scale(acceleration.y / magnitude) * 36 * radians,
                 scale(acceleration.x / magnitude) * 31 * radians};
    }

    if (startup_ < 0.35f) {
        startup_ += dt;
        return false;
    }
    impulseAge_ += dt;
    // Require a strong lateral impulse and two reversals. A quick tilt or a single bump does not count.
    const float threshold = 0.30f * clamp(dt / 0.020f, 0.8f, 1.6f);
    if (fabsf(delta.y) < threshold) return false;
    if (impulseAge_ > 0.24f) {
        impulse_ = delta.y;
        impulseAge_ = 0;
        reversals_ = 0;
    } else if (impulseAge_ >= 0.04f && delta.y * impulse_ < 0) {
        impulse_ = delta.y;
        impulseAge_ = 0;
        if (++reversals_ == 2) {
            impulseAge_ = 1;
            return true;
        }
    }
    return false;
}

void Aquarium::Water::reset() {
    for (float& d : depth) d = kRestDepth;
    for (float& u : speed) u = 0;
    for (float& dy : rise) dy = 0;
}

void Aquarium::Water::step(float dt, Tilt tilt) {
    const float sideways = sinf(tilt.x);
    const float vertical = fmaxf(0.44f, cosf(tilt.x) * cosf(tilt.y));
    constexpr float width = cellWidth(kColumns);
    float transfer[kColumns];
    float incoming[kColumns] = {};
    float outgoing[kColumns] = {};
    for (float& dy : rise) dy = 0;

    // Closed walls. Each interior edge moves water between two columns.
    for (int i = 1; i < kColumns; ++i) {
        const float gradient = (depth[i] - depth[i - 1]) / width;
        const float acceleration = 236 * (sideways - vertical * gradient);
        speed[i] = clamp((speed[i] + acceleration * dt) / (1 + 1.9f * dt), -142, 142);
        const float upstream = speed[i] >= 0 ? depth[i - 1] : depth[i];
        const float amount = speed[i] * upstream * dt / width;
        transfer[i] = amount;
        outgoing[amount >= 0 ? i - 1 : i] += fabsf(amount);
        incoming[amount >= 0 ? i : i - 1] += fabsf(amount);
    }
    for (int i = 1; i < kColumns; ++i) {
        const float amount = transfer[i];
        if (amount == 0) continue;
        const int from = amount > 0 ? i - 1 : i;
        const int to = amount > 0 ? i : i - 1;
        const float available = (depth[from] - 10) / outgoing[from];
        const float space = (kMaxDepth - depth[to]) / incoming[to];
        const float fraction = clamp(fminf(available, space), 0, 1);
        const float moved = fabsf(amount) * fraction;
        rise[from] -= moved;
        rise[to] += moved;
        speed[i] *= 0.76f + 0.24f * fraction;
    }
    for (int i = 0; i < kColumns; ++i) {
        depth[i] += rise[i];
        rise[i] /= dt;
    }
}

float Aquarium::Water::surface(float x) const {
    return kFloor - interpolate(depth, (x - kLeft) / cellWidth(kColumns) - 0.5f);
}

float Aquarium::Water::horizontal(float x, float y) const {
    const float current = interpolate(speed, (x - kLeft) / cellWidth(kColumns));
    const float distance = clamp((kFloor - y) / (kFloor - surface(x)), 0, 1);
    return current * (0.26f + 0.74f * distance);
}

float Aquarium::Water::vertical(float x, float y) const {
    const float distance = clamp((kFloor - y) / (kFloor - surface(x)), 0, 1);
    return clamp(-interpolate(rise, (x - kLeft) / cellWidth(kColumns) - 0.5f) * distance, -95, 95);
}

void Aquarium::Water::splash(float x, float force) {
    for (int i = 1; i < kColumns; ++i) {
        const float d = (kLeft + i * cellWidth(kColumns) - x) / 13;
        speed[i] += force * d * expf(-d * d);
    }
}

void Aquarium::reset(uint32_t seed) {
    // 鱼数量可超过调色板数量，颜色循环使用
    randomState_ = seed ? seed : 0x4c1aaa91U;
    tilt_ = {0, 0};
    ambience_ = {};
    effect_ = {};
    time_ = remainder_ = searchIn_ = shakeCooldown_ = tiltAgitation_ = 0;
    foodPriority_ = 0;
    eaten_ = 0;
    growthDirty_ = false;
    activeFish_ = 3;
    scoop_ = {};
    for(auto& bubble:catchBubbles_)bubble={};
    if (!++fishRevision_) ++fishRevision_;
    water_.reset();
    for (auto& encounters : closeFor_) {
        for (float& duration : encounters) duration = 0;
    }
    for (Pellet& pellet : pellets_) pellet = {};
    for (Bite& bite : bites_) bite = {};
    for (SplashDrop& drop : splashes_) drop = {};

    int available[kFishPaletteCount];
    for (int i = 0; i < kFishPaletteCount; ++i) available[i] = i;
    for (int i = 0; i < activeFish_; ++i) {
        const int remaining = kFishPaletteCount - i;
        const int selected = static_cast<int>(random() * remaining);
        const int paletteIndex = available[selected];
        const FishPalette& palette = kFishPalettes[paletteIndex];
        available[selected] = available[remaining - 1];
        const FishStyle& style = kFishStyles[i % kFishStyleCount];
        const FishFormStyle& form = style.forms[0];
        const int facing = (i % 2 == 0) ? 1 : -1;
        Fish& fish = fish_[i];
        fish = {};
        fish.x = (facing > 0 ? 62 : 177) + mix(-8, 8, random());
        fish.y = style.lane + mix(-8, 8, random());
        fish.vx = facing * style.cruisingSpeed * form.speedMultiplier;
        fish.radius = form.radius;
        fish.halfWidth = form.halfWidth;
        fish.halfHeight = form.halfHeight;
        fish.swimPhase = random() * kSwimCycle;
        fish.kickPhase = random() * kSwimCycle;
        fish.facing = fish.biteSide = facing;
        fish.target = fish.following = -1;
        fish.bodyPalette = paletteIndex;
        fish.finVariant = random() < 0.5f ? 0 : 1;
        fish.body = palette.body;
        fish.fin = palette.fins[fish.finVariant];
        fish.stage = GrowthStage::Fry;
        chooseRoute(i);
    }
    for (int i = 0; i < static_cast<int>(sizeof(bubbles_) / sizeof(bubbles_[0])); ++i) resetBubble(i, true);
    resetEvents(seed ^ 0x9e3779b9u);
}

float Aquarium::eventRandom() {
    eventRandomState_ ^= eventRandomState_ << 13;
    eventRandomState_ ^= eventRandomState_ >> 17;
    eventRandomState_ ^= eventRandomState_ << 5;
    return (eventRandomState_ >> 8) * (1.0f / 16777216.0f);
}

void Aquarium::refillEventBag() {
    for (int index = 0; index < 6; ++index) event_.bag[index] = index + 1;
    for (int index = 5; index > 0; --index) {
        const int selected = static_cast<int>(eventRandom() * (index + 1));
        const uint8_t value = event_.bag[index];
        event_.bag[index] = event_.bag[selected];
        event_.bag[selected] = value;
    }
    if (event_.last != AquariumEvent::None &&
        event_.bag[0] == static_cast<uint8_t>(event_.last)) {
        const uint8_t value = event_.bag[0];
        event_.bag[0] = event_.bag[1];
        event_.bag[1] = value;
    }
    event_.bagPosition = 0;
}

void Aquarium::resetEvents(uint32_t seed) {
    event_ = {};
    eventRandomState_ = seed ? seed : 0xa341316cu;
    event_.bagPosition = 6;
    event_.nextIn = mix(kFirstEventMin, kFirstEventMax, eventRandom());
}

void Aquarium::beginEvent(AquariumEvent kind) {
    event_.kind = kind;
    event_.age = 0;
    event_.seed = eventRandomState_ ^ static_cast<uint32_t>(kind) * 0x45d9f3bu;
    event_.direction = eventRandom() < 0.5f ? -1 : 1;
    event_.variant = static_cast<uint8_t>(eventRandom() * 4);
    event_.x = mix(35, 205, eventRandom());
    event_.y = mix(80, 195, eventRandom());
    switch (kind) {
        case AquariumEvent::Jellyfish: event_.duration = mix(18, 24, eventRandom()); break;
        case AquariumEvent::Sardines: event_.duration = mix(8, 11, eventRandom()); break;
        case AquariumEvent::Starfish: event_.duration = mix(20, 28, eventRandom()); break;
        case AquariumEvent::Storm: event_.duration = mix(9, 13, eventRandom()); break;
        case AquariumEvent::CoralBloom: event_.duration = mix(14, 20, eventRandom()); break;
        case AquariumEvent::BubbleRing: event_.duration = mix(8, 12, eventRandom()); break;
        default: return;
    }
    if (event_.started != UINT32_MAX) ++event_.started;
    const int countIndex = static_cast<int>(kind) - 1;
    if (event_.counts[countIndex] != UINT16_MAX) ++event_.counts[countIndex];
}

void Aquarium::finishEvent() {
    event_.last = event_.kind;
    event_.kind = AquariumEvent::None;
    event_.age = event_.duration = 0;
    if (event_.completed != UINT32_MAX) ++event_.completed;
#ifdef HOLOFISH_EVENT_DEMO
    event_.nextIn = mix(kEventGapMin, kEventGapMax, eventRandom());
#else
    const float uniform = fmaxf(0.0001f, 1.0f - eventRandom());
    event_.nextIn = fminf(kEventGapMax, kEventGapMin - 210.0f * logf(uniform));
#endif
}

void Aquarium::stepEvent() {
    if (event_.kind == AquariumEvent::None) {
        event_.nextIn -= kStep;
        if (event_.nextIn <= 0) {
            if (event_.bagPosition >= 6) refillEventBag();
            beginEvent(static_cast<AquariumEvent>(event_.bag[event_.bagPosition++]));
        }
        return;
    }
    event_.age += kStep;
    if (event_.kind == AquariumEvent::BubbleRing) {
        event_.y -= 17.0f * kStep;
        event_.x = clamp(event_.x + water_.horizontal(event_.x, event_.y) * 0.06f * kStep,
                         kLeft + 30, kRight - 30);
        if (event_.y < water_.surface(event_.x) + 22) finishEvent();
    }
    if (event_.kind != AquariumEvent::None && event_.age >= event_.duration) finishEvent();
}

AquariumEventStatus Aquarium::eventStatus() const {
    AquariumEventStatus status;
    status.current = event_.kind;
    status.last = event_.last;
    status.remainingMs = event_.kind == AquariumEvent::None ? 0 :
        static_cast<uint32_t>(fmaxf(0, event_.duration - event_.age) * 1000);
    status.nextInMs = event_.kind == AquariumEvent::None ?
        static_cast<uint32_t>(fmaxf(0, event_.nextIn) * 1000) : 0;
    status.started = event_.started;
    status.completed = event_.completed;
    memcpy(status.counts, event_.counts, sizeof(status.counts));
    return status;
}

void Aquarium::triggerRandomEvent() {
    if (event_.kind != AquariumEvent::None) return;
    if (event_.bagPosition >= 6) refillEventBag();
    beginEvent(static_cast<AquariumEvent>(event_.bag[event_.bagPosition++]));
}

Species Aquarium::species(int index) const {
    return index >= 0 && index < activeFish_ ? fish_[index].species : Species::Fish;
}
bool Aquarium::setSpecies(int index, Species value) {
    if (index < 0 || index >= activeFish_ || static_cast<unsigned>(value) > 3) return false;
    if (fish_[index].species != value) { fish_[index].species = value; applyStage(index,fish_[index].stage,false); growthDirty_ = true; }
    return true;
}

bool Aquarium::addFish() {
    if (activeFish_ >= kMaxFish) return false;
    const int i = activeFish_;
    const FishStyle& style = kFishStyles[i % kFishStyleCount];
    const FishFormStyle& form = style.forms[0];
    const uint8_t bodyPalette = static_cast<uint8_t>(random() * kFishPaletteCount) % kFishPaletteCount;
    const FishPalette& palette = kFishPalettes[bodyPalette];
    const int facing = (i % 2 == 0) ? 1 : -1;
    Fish& fish = fish_[i];
    fish = {};
    fish.x = kLeft + 20 + random() * (kRight - kLeft - 40);
    fish.y = water_.surface(fish.x) - 50;  // 从水面上方 50px 落下
    fish.vx = facing * style.cruisingSpeed * form.speedMultiplier;
    fish.vy = 0;
    fish.falling = 1.0f;
    fish.radius = form.radius;
    fish.halfWidth = form.halfWidth;
    fish.halfHeight = form.halfHeight;
    fish.swimPhase = random() * kSwimCycle;
    fish.kickPhase = random() * kSwimCycle;
    fish.facing = fish.biteSide = facing;
    fish.target = fish.following = -1;
    fish.bodyPalette = bodyPalette;
    fish.finVariant = random() < 0.5f ? 0 : 1;
    fish.body = palette.body;
    fish.fin = palette.fins[fish.finVariant];
    fish.stage = GrowthStage::Fry;
    const float choice = random();
    fish.species = choice < 0.70f ? Species::Fish : choice < 0.80f ? Species::Jellyfish : choice < 0.90f ? Species::Seahorse : Species::Octopus;
    ++activeFish_;
    if(fish.species!=Species::Fish){fish.radius=(fish.species==Species::Seahorse?12.f:9.f)*0.70f;
        fish.halfWidth=15*0.70f;fish.halfHeight=16*0.70f;}
    if (!++fishRevision_) ++fishRevision_;
    growthDirty_ = true;
    chooseRoute(i);
    return true;
}

bool Aquarium::removeFish(int index) {
    if (index < 0 || index >= activeFish_) return false;
    // Move complete fish records: meals, shape, colour and swim state stay together.
    for (int i = index; i + 1 < activeFish_; ++i) { fish_[i] = fish_[i + 1]; bites_[i] = bites_[i + 1]; }
    fish_[--activeFish_] = {}; bites_[activeFish_] = {};
    for (auto& row : closeFor_) for (float& duration : row) duration = 0;
    foodPriority_ = 0;
    for (int i = 0; i < activeFish_; ++i) {
        fish_[i].target = fish_[i].following = -1;
    }
    if (!++fishRevision_) ++fishRevision_;
    growthDirty_ = true;
    return true;
}

bool Aquarium::scoopFish() {
    if (activeFish_ == 0 || scoop_.active) return false;
    const int index = activeFish_ - 1;
    ScoopState next;
    next.fish = fish_[index]; next.style = index % kFishStyleCount;
    next.shown = displayStage(index); next.active = true;
    if (!removeFish(index)) return false;
    // Atomic removal is complete before Applied ACK. Rendering a detached copy
    // cannot feed, remove another slot, or resurrect a deleted fish.
    scoop_ = next;
    return true;
}

bool Aquarium::setAmbience(AmbienceInput input) {
    if (!isfinite(input.quiet) || !isfinite(input.music) || !isfinite(input.beat)) return false;
    ambience_.quiet = clamp(input.quiet, 0, 1);
    ambience_.music = clamp(input.music, 0, 1);
    ambience_.beat = clamp(input.beat, 0, 1);
    return true;
}

bool Aquarium::triggerVisualEffect(VisualEffect effect, float strength) {
    if (!isfinite(strength)) return false;
    strength = clamp(strength, 0, 1);
    if (strength <= 0) return false;
    switch (effect) {
        case VisualEffect::Startle:
            if (effect_.startleCooldown > 0) return false;
            // This only changes steering state: no pellet, meal, or growth path is touched.
            effect_.startleFor = mix(0.42f, 0.78f, strength);
            effect_.startleStrength = strength;
            effect_.startleCooldown = mix(0.75f, 1.10f, strength);
            scatterFish(kLeft + random() * (kRight - kLeft), strength, false);
            return true;
        case VisualEffect::Clap:
            if (effect_.clapCooldown > 0) return false;
            effect_.clapAge = 0;
            effect_.clapFor = mix(0.52f, 0.86f, strength);
            effect_.clapCooldown = mix(0.28f, 0.48f, strength);
            effect_.clapX = mix(kLeft + 30, kRight - 30, random());
            effect_.clapY = water_.surface(effect_.clapX) + mix(11, 24, random());
            effect_.clapStrength = strength;
            effect_.clapVariant = static_cast<uint8_t>(random() * 4);
            water_.splash(effect_.clapX, mix(5, 13, strength));
            return true;
        default:
            return false;
    }
}

float Aquarium::random() {
    randomState_ ^= randomState_ << 13;
    randomState_ ^= randomState_ >> 17;
    randomState_ ^= randomState_ << 5;
    return (randomState_ >> 8) * (1.0f / 16777216.0f);
}

void Aquarium::resetBubble(int index, bool scatterPosition) {
    constexpr int sources[] = {37, 101, 151, 202};
    Bubble& bubble = bubbles_[index];
    bubble.x = sources[index % 4] + (random() - 0.5f) * 16;
    bubble.y = scatterPosition ? mix(water_.surface(bubble.x) + 9, kFloor - 3, random()) : kFloor - 2;
    bubble.rise = 14 + random() * 16;
    bubble.phase = random() * 6.2832f;
    bubble.size = random() * 3;
}

void Aquarium::scatterFish(float x, float strength, bool preserveFood) {
    const float boundedX = clamp(x, kLeft, kRight);
    const float boundedStrength = clamp(strength, 0, 1);
    for (int i = 0; i < activeFish_; ++i) {
        Fish& fish = fish_[i];
        if (preserveFood && fish.target >= 0) continue;
        const float lowX = kLeft + fish.radius + 4;
        const float highX = kRight - fish.radius - 4;
        int direction = fish.x >= boundedX ? 1 : -1;
        if ((direction > 0 ? highX - fish.x : fish.x - lowX) < 20) direction = -direction;
        fish.goalX = clamp(fish.x + direction * mix(28, mix(47, 72, boundedStrength), random()),
                           lowX, highX);
        const float vertical = (random() < 0.72f ? 1 : -1) * mix(14, 42, random()) *
            mix(0.65f, 1.0f, boundedStrength);
        fish.goalY = clamp(fish.y + vertical, minFishY(fish, fish.x), maxFishY(fish));
        fish.cruise = fmaxf(fish.cruise, mix(34, 57, boundedStrength));
        fish.kickPhase = 0;
        fish.yieldingFor = mix(0.24f, mix(0.48f, 0.72f, boundedStrength), random());
        fish.routeFor = fish.yieldingFor + mix(0.18f, 0.34f, random());
        fish.reactIn = fmaxf(fish.reactIn, fish.yieldingFor + mix(0.06f, 0.31f, random()));
        fish.following = -1;
        if (!preserveFood) fish.target = -1;
    }
}

int Aquarium::pelletCount() const {
    int count = 0;
    for (const Pellet& pellet : pellets_) if (pellet.state != PelletState::Empty) ++count;
    return count;
}

void Aquarium::sceneShake(int& x, int& y) const {
    const float strength = clamp(effect_.scrambleFor / 0.26f, 0, 1);
    x = rounded(2.0f * strength * sinf(time_ * 77));
    y = rounded(1.6f * strength * cosf(time_ * 91));
}

bool Aquarium::shake(float x) {
    if (!isfinite(x) || shakeCooldown_ > 0) return false;
    Pellet* slot = nullptr;
    for (Pellet& pellet : pellets_) {
        if (pellet.state == PelletState::Empty) {
            slot = &pellet;
            break;
        }
    }
    if (!slot) return false;

    x = clamp(x, kLeft, kRight);
    shakeCooldown_ = 0.35f;
    slot->x = clamp(x + (random() - 0.5f) * 36, kLeft + 10, kRight - 10);
    slot->age = -0.02f;
    slot->state = PelletState::Pending;
    scatterFish(x, 0.72f, false);
    return true;
}

uint32_t Aquarium::meals(int index) const {
    return (index >= 0 && index < activeFish_) ? fish_[index].meals : 0;
}

FishColors Aquarium::fishColors(int index) const {
    if (index < 0 || index >= activeFish_) return {};
    return {fish_[index].bodyPalette, fish_[index].finVariant};
}

bool Aquarium::setFishColors(int index, FishColors colors) {
    if (index < 0 || index >= activeFish_ || colors.bodyPalette >= kFishPaletteCount || colors.finVariant > 1) return false;
    Fish& fish = fish_[index];
    if (fish.bodyPalette != colors.bodyPalette || fish.finVariant != colors.finVariant) growthDirty_ = true;
    fish.bodyPalette = colors.bodyPalette;
    fish.finVariant = colors.finVariant;
    fish.body = kFishPalettes[colors.bodyPalette].body;
    fish.fin = kFishPalettes[colors.bodyPalette].fins[colors.finVariant];
    return true;
}

GrowthStage Aquarium::stage(int index) const {
    return (index >= 0 && index < activeFish_) ? fish_[index].stage : GrowthStage::Fry;
}

GrowthStage Aquarium::displayStage(int index) const {
#ifdef HOLOFISH_GROWTH_FORM_DEMO
    constexpr GrowthStage demoStages[kMaxFish] = {
        GrowthStage::Fry, GrowthStage::Juvenile, GrowthStage::SparklingAdult,
    };
    return (index >= 0 && index < activeFish_) ? demoStages[index] : GrowthStage::Fry;
#else
    return stage(index);
#endif
}

void Aquarium::applyStage(int index, GrowthStage stage, bool animate) {
    Fish& fish = fish_[index];
    const FishFormStyle& form = formFor(index, stage);
    const bool changed = fish.stage != stage;
    const float oldWidth = fish.halfWidth;
    fish.stage = stage;
    fish.radius = form.radius;
    fish.halfWidth = form.halfWidth;
    fish.halfHeight = form.halfHeight;
    if (fish.species != Species::Fish) {
        const float scale=stage==GrowthStage::Fry?0.70f:stage==GrowthStage::Juvenile?1.0f:1.28f;
        fish.halfHeight=16*scale;
        fish.halfWidth=15*scale;
        fish.radius=(fish.species==Species::Seahorse?12.f:9.f)*scale;
    }
    const float lowX = kLeft + fish.radius + 4;
    const float highX = kRight - fish.radius - 4;
    fish.x = clamp(fish.x, lowX, highX);
    fish.goalX = fish.goalX == 0 ? 0 : clamp(fish.goalX, lowX, highX);
    fish.y = clamp(fish.y, minFishY(fish, fish.x), maxFishY(fish));
    fish.goalY = fish.goalY == 0 ? 0 : clamp(fish.goalY, minFishY(fish, fish.goalX), maxFishY(fish));
    fish.routeFor = 0;
    if (animate && changed) {
        fish.growthFromScale = clamp(oldWidth / fish.halfWidth, 0.50f, 1.0f);
        fish.transitionFor = kGrowthTransitionSeconds;
    } else if (!animate) {
        fish.growthFromScale = 1.0f;
        fish.transitionFor = 0;
    }
}

void Aquarium::setMeals(const uint32_t values[], int count) {
    for (int i = 0; i < activeFish_; ++i) {
        fish_[i].meals = (values && i < count) ? values[i] : 0;
        applyStage(i, stageForMeals(fish_[i].meals), false);
#ifdef HOLOFISH_GROWTH_FORM_DEMO
        const FishFormStyle& demoForm = formFor(i, displayStage(i));
        fish_[i].radius = demoForm.radius;
        fish_[i].halfWidth = demoForm.halfWidth;
        fish_[i].halfHeight = demoForm.halfHeight;
#endif
        fish_[i].transitionFor = 0;
    }
    growthDirty_ = false;
}

bool Aquarium::consumeGrowthDirty() {
    const bool dirty = growthDirty_;
    growthDirty_ = false;
    return dirty;
}

void Aquarium::update(float seconds, Tilt tilt) {
    if (!isfinite(seconds) || !isfinite(tilt.x) || !isfinite(tilt.y)) return;
    remainder_ += clamp(seconds, 0, 0.10f);
    const Tilt bounded = {clamp(tilt.x, -0.96f, 0.96f), clamp(tilt.y, -0.55f, 0.55f)};
    while (remainder_ >= kStep) {
        step(bounded);
        remainder_ -= kStep;
    }
}

void Aquarium::step(Tilt targetTilt) {
    time_ += kStep;
    if (time_ >= 6283.1853f) time_ -= 6283.1853f;
    shakeCooldown_ = fmaxf(0, shakeCooldown_ - kStep);
    effect_.startleCooldown = fmaxf(0, effect_.startleCooldown - kStep);
    effect_.clapCooldown = fmaxf(0, effect_.clapCooldown - kStep);
    effect_.startleFor = fmaxf(0, effect_.startleFor - kStep);
    if (effect_.startleFor <= 0) effect_.startleStrength = 0;
    if (effect_.clapFor > 0) {
        effect_.clapAge += kStep;
        effect_.clapFor = fmaxf(0, effect_.clapFor - kStep);
    }
    tilt_.x = mix(tilt_.x, targetTilt.x, 0.08378f);
    tilt_.y = mix(tilt_.y, targetTilt.y, 0.06838f);
    const float tiltDemand = clamp(fmaxf(fabsf(sinf(tilt_.x)), 1.25f * fabsf(sinf(tilt_.y))) / 0.55f, 0, 1);
    tiltAgitation_ = mix(tiltAgitation_, tiltDemand, tiltDemand > tiltAgitation_ ? 0.035f : 0.010f);
    effect_.scrambleFor = fmaxf(0, effect_.scrambleFor - kStep);
    effect_.scrambleCooldown = fmaxf(0, effect_.scrambleCooldown - kStep);
    water_.step(kStep, tilt_);
    if (scoop_.active) {
        const float oldAge = scoop_.age; scoop_.age += kStep;
        const float x = clamp(scoop_.fish.x, 40, kWidth-40);
        // Match the descending net centre crossing the current water surface.
        const float targetDepth = clamp(scoop_.fish.y, water_.surface(x)+24, kFloor-26);
        const float entryAge = 0.38f * (water_.surface(x)+44) / (targetDepth+44);
        if (oldAge < entryAge && scoop_.age >= entryAge) { water_.splash(x,5); spawnSplash(x,water_.surface(x)); }
        if (oldAge < 0.38f && scoop_.age >= 0.38f) {
            for (int i=0;i<6;++i) { auto& bubble=catchBubbles_[i]; bubble.x=clamp(x+(i-2.5f)*4,kLeft+3,kRight-3);
                bubble.y=targetDepth+6+(i%3)*4; bubble.rise=18+i*2; bubble.life=1.15f+i*.04f; }
        }
        const float lift = clamp((scoop_.age-0.53f)/0.92f,0,1);
        const float eased = lift*lift*(3-2*lift);
        const float targetY = clamp(scoop_.fish.y,water_.surface(x)+24,kFloor-26);
        if (!scoop_.lifted && scoop_.age>0.53f && mix(targetY,-48,eased)<water_.surface(x)) {
            scoop_.lifted=true;water_.splash(x,-8);spawnSplash(x,water_.surface(x));
        }
        if (scoop_.age >= 1.45f) scoop_.active=false;
    }
    for(auto& bubble:catchBubbles_)if(bubble.life>0){
        bubble.life=fmaxf(0,bubble.life-kStep);bubble.y-=bubble.rise*kStep;
        bubble.x=clamp(bubble.x+sinf(time_*5+bubble.rise)*3*kStep,kLeft+3,kRight-3);
        if(bubble.y<=water_.surface(bubble.x)+2)bubble.life=0;
    }
    stepEvent();
    movePellets();

    const float roll = sinf(tilt_.x);
    const float pitch = sinf(tilt_.y);
    for (int i = 0; i < static_cast<int>(sizeof(bubbles_) / sizeof(bubbles_[0])); ++i) {
        Bubble& bubble = bubbles_[i];
        const float flow = water_.horizontal(bubble.x, bubble.y);
        const float meander = 3.1f * sinf(time_ * 2.1f + bubble.phase);
        bubble.x = clamp(bubble.x + (0.63f * flow - roll * bubble.rise + meander) * kStep,
                         kLeft + 3, kRight - 3);
        bubble.y += (-bubble.rise * (1 - 0.39f * pitch) +
            0.22f * water_.vertical(bubble.x, bubble.y)) * kStep;
        if (bubble.y < water_.surface(bubble.x) + 1) resetBubble(i, false);
    }

    searchIn_ -= kStep;
    if (searchIn_ <= 0) {
        assignFood();
        searchIn_ = 0.17f;
    }
    Steering steering[kMaxFish] = {};
    steerAroundNeighbors(steering);
    for (int i = 0; i < activeFish_; ++i) {
        bites_[i].remaining -= kStep;
        Fish& fish = fish_[i];
        if (fish.falling > 0) {
            // 从水面落下
            fish.falling -= kStep;
            fish.vy += 220 * kStep;
            fish.y += fish.vy * kStep;
            if (fish.y >= water_.surface(fish.x)) {
                fish.y = water_.surface(fish.x);
                spawnSplash(fish.x, fish.y);
                water_.splash(fish.x, 8);
                fish.falling = 0;
                fish.vy = 0;
            }
        } else {
            swim(i, steering[i]);
        }
        fish.transitionFor = fmaxf(0, fish.transitionFor - kStep);
        const FishStyle& style = kFishStyles[i % kFishStyleCount];
        const FishFormStyle& form = formFor(i, displayStage(i));
        fish.swimPhase += kStep * style.beat * form.beatMultiplier *
            mix(0.9f, 1.65f, swimEffort(fish.vx, fish.vy));
        if (fish.swimPhase >= kSwimCycle) fish.swimPhase -= kSwimCycle;
    }

    // 水花粒子更新
    for (SplashDrop& drop : splashes_) {
        if (drop.life == 0) continue;
        drop.x += drop.vx * kStep;
        drop.y += drop.vy * kStep;
        drop.vy += 150 * kStep;
        --drop.life;
    }
}

void Aquarium::movePellets() {
    const float roll = sinf(tilt_.x);
    const float pitch = sinf(tilt_.y);
    for (Pellet& pellet : pellets_) {
        if (pellet.state == PelletState::Empty) continue;
        pellet.age += kStep;
        if (pellet.state == PelletState::Pending) {
            if (pellet.age < 0) continue;
            pellet.y = water_.surface(pellet.x) - 50;
            pellet.vx = (random() - 0.5f) * 19;
            pellet.vy = 18;
            pellet.sink = 14 + random() * 10;
            pellet.state = PelletState::Dry;
        }
        if (pellet.age > (pellet.y >= kFloor - 12 ? 21 : 32)) {
            pellet.state = PelletState::Empty;
            continue;
        }
        if (pellet.state == PelletState::Dry && pellet.y >= water_.surface(pellet.x)) {
            pellet.state = PelletState::Wet;
            pellet.vy *= 0.6f;
            spawnSplash(pellet.x, water_.surface(pellet.x));
            water_.splash(pellet.x, 6);
        }
        const bool wet = pellet.state == PelletState::Wet;
        if (wet) {
            pellet.vx = mix(pellet.vx, 0.75f * water_.horizontal(pellet.x, pellet.y) + roll * 15, 0.03278f);
            pellet.vy = mix(pellet.vy, pellet.sink * (1 + 0.38f * pitch) +
                0.2f * water_.vertical(pellet.x, pellet.y), 0.04081f);
        } else {
            pellet.vy += 115 * kStep;
        }
        pellet.x = clamp(pellet.x + pellet.vx * kStep, kLeft + 8, kRight - 8);
        pellet.y = clamp(pellet.y + pellet.vy * kStep, wet ? water_.surface(pellet.x) + 2 : kTop - 2, kFloor - 7);
    }
}

void Aquarium::spawnSplash(float x, float y) {
    for (int i = 0; i < 16; ++i) {
        for (SplashDrop& drop : splashes_) {
            if (drop.life == 0) {
                drop.x = x;
                drop.y = y;
                drop.vx = (random() - 0.5f) * 64;
                drop.vy = -24 - random() * 42;
                drop.life = 18 + static_cast<uint8_t>(random() * 10);
                break;
            }
        }
    }
}

void Aquarium::assignFood() {
    constexpr int kFeedingFish = 2;
    struct Approach {
        const Fish* fish;
        float x, y;
        int pellet, side;
    };
    Approach approaches[kFeedingFish];
    uint8_t claimed[kPellets] = {};
    int feeding = 0;
    for (int offset = 0; offset < activeFish_; ++offset) {
        Fish& fish = fish_[(foodPriority_ + offset) % activeFish_];
        // Leave room for the fish approaching food while others keep swimming.
        if (fish.reactIn > 0 || feeding >= kFeedingFish) {
            fish.target = -1;
            continue;
        }
        int best = -1;
        int side = fish.facing;
        float bestScore = INFINITY;
        float bestX = 0;
        float bestY = 0;
        for (int i = 0; i < kPellets; ++i) {
            const Pellet& pellet = pellets_[i];
            if (pellet.state != PelletState::Wet || claimed[i] >= 2) continue;
            for (int candidate = -1; candidate <= 1; candidate += 2) {
                const float center = pellet.x - candidate * fish.radius;
                const float x = clamp(center, kLeft + fish.radius + 4, kRight - fish.radius - 4);
                const float y = clamp(pellet.y, minFishY(fish, x), maxFishY(fish));
                const float wall = fabsf(center - x);
                const float depthGap = pellet.y - y;
                if (wall * wall + depthGap * depthGap >= kBiteReachSquared) continue;
                bool free = true;
                for (int j = 0; j < feeding; ++j) {
                    const Approach& other = approaches[j];
                    if (other.pellet == i) {
                        if (other.side == candidate) { free = false; break; }
                        continue;  // Two contenders may approach the same pellet from opposite sides.
                    }
                    if (fabsf(x - other.x) < fish.halfWidth + other.fish->halfWidth + 3 &&
                        fabsf(y - other.y) < fish.halfHeight + other.fish->halfHeight + 3) {
                        free = false;
                        break;
                    }
                }
                if (!free) continue;
                const float dx = x - fish.x;
                const float dy = y - fish.y;
                const float score = sqrtf(dx * dx + dy * dy) + 5 * wall
                    + (candidate == fish.facing ? 0 : 8)
                    - (i == fish.target && candidate == fish.biteSide ? 15 : 0);
                if (score < bestScore) {
                    bestScore = score;
                    best = i;
                    side = candidate;
                    bestX = x;
                    bestY = y;
                }
            }
        }
        fish.target = best;
        fish.biteSide = side;
        if (best >= 0) {
            ++claimed[best];
            approaches[feeding++] = {&fish, bestX, bestY, best, side};
        }
    }
    if (feeding >= 2 && effect_.scrambleCooldown <= 0) {
        const auto& a = approaches[0]; const auto& b = approaches[1];
        const float dx = a.fish->x - b.fish->x, dy = a.fish->y - b.fish->y;
        if (dx*dx + dy*dy < 85*85) {
            effect_.scrambleFor = 0.26f; effect_.scrambleCooldown = 1.1f;
            water_.splash((a.x + b.x) * 0.5f, 2.0f);
        }
    }
}

void Aquarium::chooseRoute(int index) {
    Fish& fish = fish_[index];
    const FishStyle& style = kFishStyles[index % kFishStyleCount];
    const float lowX = kLeft + fish.radius + 4;
    const float highX = kRight - fish.radius - 4;
    const bool spawning = fish.goalX == 0;
    int direction = spawning ? fish.facing : (fish.goalX > fish.x ? 1 : -1);
    const float room = direction > 0 ? highX - fish.x : fish.x - lowX;
    const float roomBehind = highX - lowX - room;
    if (room < 34 || (!spawning && roomBehind > 60 && random() < 0.24f)) direction = -direction;
    fish.goalX = clamp(fish.x + direction * mix(60, 155, random()), lowX, highX);
    const float preferredDepth = style.lane;
    fish.goalY = mix(preferredDepth, mix(56, 197, random()), 0.83f);
    const FishFormStyle& form = formFor(index, displayStage(index));
    fish.cruise = style.cruisingSpeed * form.speedMultiplier * mix(0.70f, 1.36f, random());
    if (fish.species == Species::Jellyfish) fish.cruise *= 0.62f;
    if (fish.species == Species::Seahorse) fish.cruise *= 0.76f;
    fish.routeFor = mix(2.0f, 5.5f, random()) * mix(1.0f, 0.58f, tiltAgitation_);
    fish.following = -1;
    if (!spawning && fish.yieldingFor <= 0 && random() < 0.50f) {
        fish.following = findLeader(index);
        if (fish.following >= 0) fish.routeFor = mix(0.85f, 1.65f, random());
    }
}

int Aquarium::findLeader(int index) const {
    const Fish& fish = fish_[index];
    int best = -1;
    float nearest = INFINITY;
    for (int j = 0; j < activeFish_; ++j) {
        if (index == j) continue;
        const Fish& other = fish_[j];
        if (other.facing != fish.facing || other.target >= 0 || other.following >= 0 ||
            other.yieldingFor > 0 || fish.facing * other.vx < 10) continue;
        const float ahead = fish.facing * (other.x - fish.x);
        const float depth = fabsf(other.y - fish.y);
        const float spacing = fish.halfWidth + other.halfWidth;
        if (ahead < spacing || ahead > spacing + 42 || depth > 36) continue;
        const float distance = ahead + depth;
        if (distance < nearest) {
            nearest = distance;
            best = j;
        }
    }
    return best;
}

float Aquarium::minFishY(const Fish& fish, float x) const {
    return fminf(maxFishY(fish) - 1, water_.surface(x) + fish.halfHeight + 6);
}

float Aquarium::maxFishY(const Fish& fish) const {
    return kFloor - fish.halfHeight - 4;
}

void Aquarium::swim(int index, Steering steering) {
    Fish& fish = fish_[index];
    const float lowX = kLeft + fish.radius + 4;
    const float highX = kRight - fish.radius - 4;
    fish.reactIn = fmaxf(0, fish.reactIn - kStep);
    fish.yieldingFor = fmaxf(0, fish.yieldingFor - kStep);
    const float minY = minFishY(fish, fish.x);
    Pellet* target = fish.target >= 0 ? &pellets_[fish.target] : nullptr;
    const bool chasing = target && target->state == PelletState::Wet;
    fish.kickPhase += kStep * (2.8f + 0.17f * index);
    if (fish.kickPhase >= kSwimCycle) fish.kickPhase -= kSwimCycle;
    float vx;
    float vy;
    if (chasing) {
        fish.following = -1;
        fish.pursueFor += kStep;
        const float mouthX = target->x - fish.biteSide * fish.radius;
        vx = clamp(4.5f * (clamp(mouthX, lowX, highX) - fish.x) + 0.34f * target->vx, -119, 119);
        vy = clamp(4.5f * (clamp(target->y, minY, maxFishY(fish)) - fish.y) + 0.48f * target->vy, -90, 99);
        fish.facing = fish.biteSide;
    } else {
        fish.pursueFor = 0;
        const float agitation = tiltAgitation_;
        fish.routeFor -= kStep * mix(1.0f, 2.15f, agitation);
        if (fish.routeFor <= 0 || (fish.following < 0 && fabsf(fish.goalX - fish.x) < 9)) chooseRoute(index);
        // A short kick increases speed, followed by a longer glide. Sustained tilt temporarily
        // shortens routes and raises real acceleration, then fades smoothly with tiltAgitation_.
        const float kick = fmaxf(0, cosf(fish.kickPhase));
        const float cruise = fish.cruise * (0.74f + 0.86f * kick * kick) *
            mix(1.0f, 1.42f, agitation);
        const float routeWander = agitation * sinf(time_ * 2.7f + index * 2.1f) * 18;
        float lane = fish.goalY + sinf(tilt_.y) * mix(38, 58, agitation) + routeWander +
            sinf(time_ * 0.92f + index * 1.6f) * 5.0f;
        vx = clamp((fish.goalX - fish.x) * mix(1.5f, 2.45f, agitation), -cruise, cruise) +
            sinf(tilt_.x) * mix(7, 24, agitation);
        if (fish.following >= 0) {
            const Fish& leader = fish_[fish.following];
            const float gap = fish.halfWidth + leader.halfWidth + 13;
            const float ahead = fish.facing * (leader.x - fish.x);
            if (leader.facing == fish.facing && leader.target < 0 && ahead > gap - 19 && ahead < gap + 49) {
                const float pace = fish.facing * leader.vx + 1.2f * (ahead - gap);
                vx = fish.facing * clamp(pace, 7, fmaxf(38, cruise));
                lane = mix(lane, leader.y, 0.55f);
            } else {
                fish.following = -1;
                fish.routeFor = 0;
            }
        }
        const float verticalLimit = mix(37, 54, agitation);
        vy = clamp((clamp(lane, minY, maxFishY(fish)) - fish.y) * mix(1.4f, 2.15f, agitation),
                   -verticalLimit, verticalLimit);
        if (effect_.startleFor > 0) {
            const float pulse = effect_.startleStrength * clamp(effect_.startleFor / 0.28f, 0, 1);
            vx += fish.facing * mix(7, 24, pulse);
            vy += sinf(time_ * 11 + index * 2.3f) * 12 * pulse;
        }
        if (fabsf(fish.vx) > 6) fish.facing = fish.vx > 0 ? 1 : -1;
    }
    // A fish pursuing food holds its course more strongly; others yield around it.
    if (!chasing) {
        if(fish.species==Species::Jellyfish){ vx*=0.72f; vy+=sinf(fish.swimPhase)*8; }
        if(fish.species==Species::Seahorse){ vx*=0.84f; vy+=sinf(time_*2+index)*3; }
        if(fish.species==Species::Octopus){ const float jet=fmaxf(0,cosf(fish.kickPhase)); vx*=0.55f+0.95f*jet*jet; }
    }
    const float yield = chasing ? 0.22f : 1.0f;
    vx += yield * clamp(steering.vx, -18, 18);
    vy += yield * clamp(steering.vy, -48, 48);
    if (fish.yieldingFor > 0 && !chasing) {
        // Give a deliberate turn more weight than small jostles from passing fish.
        const float destination = clamp(fish.goalY, minY, maxFishY(fish));
        vy = mix(vy, clamp((destination - fish.y) * 2.4f, -79, 79), 0.80f);
    }
    const float desiredVx = vx + water_.horizontal(fish.x, fish.y) * (chasing ? 0.13f : 0.47f);
    const float desiredVy = vy + water_.vertical(fish.x, fish.y) * 0.18f;
    const float responseX = chasing ? 0.064f : mix(0.04639f, 0.105f, tiltAgitation_);
    const float responseY = chasing ? 0.056f : mix(0.04081f, 0.082f, tiltAgitation_);
    const float acceleration = chasing ? 760.0f : mix(430.0f, 760.0f, tiltAgitation_);
    const float verticalAcceleration = chasing ? 640.0f : mix(390.0f, 650.0f, tiltAgitation_);
    const float nextVx = mix(fish.vx, desiredVx, responseX);
    const float nextVy = mix(fish.vy, desiredVy, responseY);
    fish.vx = clamp(fish.vx + clamp(nextVx - fish.vx, -acceleration * kStep, acceleration * kStep),
                    chasing ? -125 : -112, chasing ? 125 : 112);
    fish.vy = clamp(fish.vy + clamp(nextVy - fish.vy, -verticalAcceleration * kStep,
                                    verticalAcceleration * kStep), chasing ? -100 : -86, chasing ? 100 : 86);
    fish.x = clamp(fish.x + fish.vx * kStep, lowX, highX);
    // A wave can move the visible boundary faster than a fish can dive.
    const float depthLimit = fminf(minFishY(fish, fish.x), fish.y + 1.8f);
    fish.y = clamp(fish.y + fish.vy * kStep, depthLimit, maxFishY(fish));
    fish.biteTime -= kStep;
    if (chasing) {
        const float dx = target->x - (fish.x + fish.facing * fish.radius);
        const float dy = target->y - fish.y;
        const float biteReach = 9.0f;
        if (dx * dx + dy * dy < biteReach * biteReach) {
            target->state = PelletState::Empty;
            fish.target = -1;
            fish.biteTime = 0.31f;
            fish.reactIn = mix(0.18f, 0.55f, random());
            fish.routeFor = 0;
            bites_[index] = {0, 0, 0.18f};
            const GrowthStage previousStage = fish.stage;
            if (fish.meals != UINT32_MAX) {
                ++fish.meals;
                growthDirty_ = true;
            }
            const GrowthStage nextStage = stageForMeals(fish.meals);
            if (nextStage != previousStage) applyStage(index, nextStage, true);
            foodPriority_ = (index + 1) % activeFish_;
            ++eaten_;
        } else if (fish.pursueFor > 3.2f) {
            fish.target = -1;
            fish.reactIn = mix(0.75f, 1.10f, random());
        }
    }
}

void Aquarium::steerAroundNeighbors(Steering (&steering)[kMaxFish]) {
    constexpr float lookAhead = 0.34f;
    float longestWait = 0.69f;
    Fish* yielding = nullptr;
    const Fish* neighbor = nullptr;
    float awayX = 0;
    float awayY = 0;
    float* encounter = nullptr;
    for (int i = 0; i < activeFish_ - 1; ++i) {
        Fish& a = fish_[i];
        for (int j = i + 1; j < activeFish_; ++j) {
            Fish& b = fish_[j];
            const float dx = b.x - a.x;
            const float dy = b.y - a.y;
            const float xDir = dx >= 0 ? 1 : -1;
            const float yDir = dy >= 0 ? 1 : -1;
            const float width = a.halfWidth + b.halfWidth;
            const float height = a.halfHeight + b.halfHeight;
            const float closing = fmaxf(0, xDir * (a.vx - b.vx));
            const float approachX = fmaxf(0, fabsf(dx) - closing * lookAhead);
            const float xNear = clamp(1 - approachX / (width + 18), 0, 1);
            const float yNear = clamp(1 - fabsf(dy) / (height + 13), 0, 1);
            const float dive = 95 * xNear * yNear * yDir;
            steering[i].vy -= dive;
            steering[j].vy += dive;

            // Fish passing head-on can keep moving. Side-by-side fish also vary speed
            // at close range so they do not keep swimming on top of one another.
            if (a.facing == b.facing) {
                const float abreast = clamp(1 - fabsf(dx) / (0.72f * width), 0, 1);
                const float pace = 24 * abreast * yNear * xDir;
                steering[i].vx -= pace;
                steering[j].vx += pace;
            }

            float& closeFor = closeFor_[i][j];
            const float bodyX = dx / (width + 3);
            const float bodyY = dy / (height + 2);
            const bool close = bodyX * bodyX + bodyY * bodyY < 1;
            closeFor = close ? closeFor + kStep : 0;
            if (closeFor <= longestWait) continue;

            const bool aCanYield = a.target < 0 && a.yieldingFor <= 0;
            const bool bCanYield = b.target < 0 && b.yieldingFor <= 0;
            if (!aCanYield && !bCanYield) continue;
            // Prioritize the pair that has been close longest, then let its trailing fish peel away.
            const bool yieldA = aCanYield && (!bCanYield || xDir * a.facing > 0);
            yielding = yieldA ? &a : &b;
            neighbor = yieldA ? &b : &a;
            awayX = yieldA ? -xDir : xDir;
            awayY = yieldA ? -yDir : yDir;
            longestWait = closeFor;
            encounter = &closeFor;
        }
    }
    if (yielding) {
        breakAway(*yielding, *neighbor, awayX, awayY);
        *encounter = 0;
    }
}

void Aquarium::breakAway(Fish& fish, const Fish& neighbor, float awayX, float awayY) {
    const float lowX = kLeft + fish.radius + 4;
    const float highX = kRight - fish.radius - 4;
    const float minY = minFishY(fish, fish.x);
    const float roomAway = awayX > 0 ? highX - fish.x : fish.x - lowX;
    float directionX = fish.facing == neighbor.facing && roomAway > 60 ? awayX : fish.facing;
    float directionY = awayY;
    const float roomX = directionX > 0 ? highX - fish.x : fish.x - lowX;
    const float roomY = directionY > 0 ? maxFishY(fish) - neighbor.y : neighbor.y - minY;
    if (roomX < 34) directionX = -directionX;
    if (roomY < fish.halfHeight + neighbor.halfHeight + 12) directionY = -directionY;
    fish.goalX = clamp(fish.x + directionX * mix(74, 109, random()), lowX, highX);
    fish.goalY = clamp(neighbor.y + directionY * mix(59, 76, random()), minY, maxFishY(fish));
    fish.cruise = fmaxf(fish.cruise, 35);
    fish.kickPhase = 0;
    fish.following = -1;
    fish.routeFor = mix(2.0f, 2.6f, random());
    fish.yieldingFor = 1.6f;
    fish.reactIn = fmaxf(fish.reactIn, 0.65f);
}

void drawStatusBar(uint8_t* pixels, const StatusBarView& view) {
    if ((!view.showTime && !view.showWifi) || !pixels) return;
    const unsigned q = display_policy::validScale(view.clockScaleQuarter) ? view.clockScaleQuarter : 6;
    const int barHeight = display_policy::barHeight(view.showTime, view.showWifi, q);
    for (int y = 0; y < barHeight; ++y) memset(pixels + y * kWidth, Black, kWidth);
    Canvas canvas(pixels);
    if (view.showTime) {
        const char clock[8] = {
            view.timeValid ? static_cast<char>('0' + view.hour / 10) : '-',
            view.timeValid ? static_cast<char>('0' + view.hour % 10) : '-', ':',
            view.timeValid ? static_cast<char>('0' + view.minute / 10) : '-',
            view.timeValid ? static_cast<char>('0' + view.minute % 10) : '-', ':',
            view.timeValid ? static_cast<char>('0' + view.second / 10) : '-',
            view.timeValid ? static_cast<char>('0' + view.second % 10) : '-',
        };
        const int clockX = (kWidth - display_policy::clockWidth(q,view.showSeconds)) / 2;
        for (int index = 0; index < (view.showSeconds?8:5); ++index)
            canvas.scaledGlyph(clockX + index * display_policy::advance(q), display_policy::kClockY, clock[index], Foam, q * 0.25f);
    }
    if (view.showWifi) {
        const int iconY = (barHeight - 7) / 2;
        if (!view.wifiConnected) {
            canvas.glyph(220, iconY, 'x', Coral);
        } else {
            for (int level = 0; level < 3; ++level) {
                const Ink ink = level < view.wifiLevel ? BrightBubble : FaintBubble;
                const int x = 214 + level * 5;
                const int height = 2 + level * 2;
                for (int y = iconY + 7 - height; y < iconY + 7; ++y)
                    pixels[y * kWidth + x] = ink;
            }
        }
    }
    // No separator: the clock floats cleanly above the scene.
}

void Aquarium::draw(uint8_t* pixels) const {
    if (!pixels) return;
    memset(pixels, Black, kWidth * kHeight);
    Canvas canvas(pixels);
    int surface[kWidth];
    for (int x = kLeft; x <= kRight; ++x) {
        surface[x] = rounded(water_.surface(x));
    }

    canvas.clipBelow(surface);
    for (uint32_t i = 1; i <= 134; ++i) {
        const uint32_t hash = scatter(i * 1667);
        const int x = kLeft + (hash & 65535) % (kRight - kLeft - 3);
        const int y = 32 + (hash >> 16) % 181;
        if (y < surface[x] + 3) continue;
        const bool streak = i % 11 == 0 && fabsf(water_.horizontal(x, y)) > 20;
        const bool glint = i % 11 == 0 && sinf(time_ * 1.2f + i) > 0.2f;
        canvas.glyph(x, y, streak ? '-' : glint ? '+' : '.', streak || glint ? Glint : Dust);
    }

    if (event_.kind == AquariumEvent::Jellyfish) {
        const float progress = event_.age / event_.duration;
        for (int jelly = 0; jelly < 2; ++jelly) {
            const float offset = jelly * 72.0f;
            const float x = event_.direction > 0 ? kLeft - 35 + progress * 292 - offset :
                kRight + 35 - progress * 292 + offset;
            const float y = 75 + jelly * 55 + sinf(event_.age * 0.75f + jelly * 2.2f) * 9;
            canvas.glyph(rounded(x - 8), rounded(y - 14), '/', FishViolet);
            canvas.glyph(rounded(x - 2), rounded(y - 14), '^', BrightBubble);
            canvas.glyph(rounded(x + 4), rounded(y - 14), '\\', FishViolet);
            canvas.glyph(rounded(x - 12), rounded(y - 8), '(', FishPink);
            canvas.glyph(rounded(x - 3), rounded(y - 8), 'O', Foam);
            canvas.glyph(rounded(x + 6), rounded(y - 8), ')', FishPink);
            canvas.glyph(rounded(x - 8), rounded(y), '{', BlueBubble);
            canvas.glyph(rounded(x + 4), rounded(y), '}', BlueBubble);
            canvas.glyph(rounded(x - 8), rounded(y + 7), '|', FaintBubble);
            canvas.glyph(rounded(x + 4), rounded(y + 7), '|', FaintBubble);
        }
    } else if (event_.kind == AquariumEvent::Storm) {
        const float flash = fmodf(event_.age + event_.variant * 0.37f, 2.6f);
        if (flash < 0.13f || (flash > 0.24f && flash < 0.36f)) {
            int x = 72 + static_cast<int>(event_.seed % 95);
            int y = 49;
            for (int segment = 0; segment < 8; ++segment) {
                const char bolt = segment & 1 ? '/' : '\\';
                canvas.glyph(x, y, bolt, segment % 3 == 0 ? Foam : Crest);
                x += (segment & 1 ? -4 : 5);
                y += 12;
            }
        }
    }

    for (uint32_t i = 1; i <= 180; ++i) {
        const uint32_t hash = scatter(i * 8467);
        const int x = kLeft + (hash & 65535) % (kRight - kLeft - 2);
        const int ridge = sandRidge(x);
        const int y = ridge + (hash >> 16) % (234 - ridge);
        const Ink ink = i % 11 == 0 ? Pebble : i % 3 == 0 ? Sand : DeepSand;
        canvas.glyph(x, y, i % 19 == 0 ? '_' : i % 13 == 0 ? ':' : '.', ink);
    }

    if (event_.kind == AquariumEvent::Starfish) {
        const float progress = event_.age / event_.duration;
        const float x = event_.direction > 0 ? 28 + progress * 178 : 206 - progress * 178;
        const int y = sandRidge(rounded(x)) - 18 + rounded(sinf(event_.age * 2.2f));
        const bool pose = (static_cast<int>(event_.age * 2.0f) & 1) != 0;
        canvas.glyph(rounded(x - 6), y, '\\', Coral);
        canvas.glyph(rounded(x), y, pose ? '^' : '|', GoldDim);
        canvas.glyph(rounded(x + 6), y, '/', Coral);
        canvas.glyph(rounded(x - 6), y + 6, '-', Coral);
        canvas.glyph(rounded(x), y + 6, '*', Pink);
        canvas.glyph(rounded(x + 6), y + 6, '-', Coral);
        canvas.glyph(rounded(x - 6), y + 12, '/', Coral);
        canvas.glyph(rounded(x), y + 12, pose ? 'v' : '|', GoldDim);
        canvas.glyph(rounded(x + 6), y + 12, '\\', Coral);
    }

    for (const Plant& plant : kPlants) {
        const float tipY = plant.y - (plant.segments - 1) * 7;
        float wake = 0;
        for (int i = 0; i < activeFish_; ++i) {
            const Fish& fish = fish_[i];
            const float nearX = clamp(1 - fabsf(fish.x - plant.x) / 37, 0, 1);
            const float nearY = clamp(1 - fabsf(fish.y - tipY) / 34, 0, 1);
            wake += 0.21f * fish.vx * nearX * nearY;
        }
        const float current = clamp(water_.horizontal(plant.x, tipY) * 0.19f + wake, -22, 22);
        const float angle = 0.88f * tilt_.x + 0.23f * tilt_.y * (plant.lean >= 0 ? 1 : -1);
        drawPlant(canvas, plant, time_, angle, current);
    }
    if (event_.kind == AquariumEvent::CoralBloom) {
        const float normalized = event_.age / event_.duration;
        const float envelope = normalized < 0.3f ? normalized / 0.3f :
            normalized > 0.78f ? (1.0f - normalized) / 0.22f : 1.0f;
        constexpr int anchors[][2] = {{80, 184}, {92, 173}, {104, 187}, {87, 160}, {101, 151}, {111, 176}};
        for (int flower = 0; flower < 6; ++flower) {
            if (envelope * 7 < flower + 1) continue;
            const int x = anchors[flower][0];
            const int y = anchors[flower][1];
            canvas.glyph(x, y, normalized < 0.25f ? '.' : 'o', Coral);
            if (envelope > 0.65f) canvas.glyph(x - 1, y - 4, flower & 1 ? '+' : '*', Pink);
        }
    }

    for(const auto& bubble:catchBubbles_)if(bubble.life>0){
        const int x=rounded(bubble.x), y=rounded(bubble.y);
        if(y>surface[x]+2)canvas.glyph(x-2,y-3,bubble.life>.6f?'o':'.',bubble.life>.6f?BrightBubble:FaintBubble);
    }
    for (const Bubble& bubble : bubbles_) {
        const int x = rounded(bubble.x);
        const int y = rounded(bubble.y);
        const float depth = bubble.y - surface[x];
        const Ink ink = depth < 13 ? FaintBubble : bubble.size == 2 ? BrightBubble : BlueBubble;
        const char symbol = bubble.size == 2 ? 'O' : bubble.size == 1 ? 'o' : '.';
        canvas.glyph(x - 2, y - 3, symbol, ink);
    }
    if (event_.kind == AquariumEvent::Sardines) {
        constexpr int8_t formation[12][2] = {
            {0, 0}, {-18, -11}, {-18, 11}, {-36, -21}, {-36, 0}, {-36, 21},
            {-54, -28}, {-54, -9}, {-54, 10}, {-54, 29}, {-72, -14}, {-72, 15},
        };
        const float progress = event_.age / event_.duration;
        const float centerX = event_.direction > 0 ? -20 + progress * 280 : 260 - progress * 280;
        const float centerY = 105 + event_.variant * 15 + sinf(event_.age * 1.6f) * 4;
        for (int sardine = 0; sardine < 12; ++sardine) {
            const int x = rounded(centerX + event_.direction * formation[sardine][0]);
            const int y = rounded(centerY + formation[sardine][1] + sinf(event_.age * 2 + sardine) * 2);
            canvas.glyph(x, y, event_.direction > 0 ? '>' : '<',
                         sardine % 3 == 0 ? Glint : sardine & 1 ? FishTeal : FishBlue);
            canvas.glyph(x - event_.direction * 5, y, '-', FaintBubble);
        }
    } else if (event_.kind == AquariumEvent::BubbleRing) {
        constexpr int8_t ring[12][2] = {
            {20,0},{17,5},{10,9},{0,10},{-10,9},{-17,5},
            {-20,0},{-17,-5},{-10,-9},{0,-10},{10,-9},{17,-5},
        };
        const float expansion = 0.45f + 0.55f * clamp(event_.age / event_.duration, 0, 1);
        for (int point = 0; point < 12; ++point) {
            const int x = rounded(event_.x + ring[point][0] * expansion);
            const int y = rounded(event_.y + ring[point][1] * expansion);
            canvas.glyph(x - 2, y - 3, point % 4 == 0 ? 'O' : 'o',
                         point % 4 == 0 ? BrightBubble : point & 1 ? BlueBubble : FaintBubble);
        }
    }
    if (effect_.clapFor > 0) {
        constexpr int8_t ring[12][2] = {
            {20,0},{17,5},{10,9},{0,10},{-10,9},{-17,5},
            {-20,0},{-17,-5},{-10,-9},{0,-10},{10,-9},{17,-5},
        };
        const float progress = clamp(effect_.clapAge / fmaxf(0.01f, effect_.clapAge + effect_.clapFor), 0, 1);
        const float expansion = mix(0.18f, mix(0.72f, 1.08f, effect_.clapStrength), progress);
        for (int point = 0; point < 12; ++point) {
            if (point & 1 && effect_.clapStrength < 0.38f) continue;
            const int x = rounded(effect_.clapX + ring[point][0] * expansion);
            const int y = rounded(effect_.clapY + ring[point][1] * expansion - progress * 5);
            canvas.glyph(x - 2, y - 3, point % 3 == 0 ? 'o' : '.',
                         point % 3 == 0 ? BrightBubble : FaintBubble);
        }
        const float glintEnvelope = clamp(1 - progress, 0, 1);
        if (glintEnvelope > 0.18f) {
            canvas.glyph(rounded(effect_.clapX - 2), rounded(effect_.clapY - 8 - progress * 12), '+', Glint);
        }
    }
    for (int i = 0; i < activeFish_; ++i) {
        const Fish& fish = fish_[i];
        if (fish.falling > 0) continue;  // 掉落的鱼稍后无裁剪绘制
        const float course = atan2f(fish.vy * fish.facing, 24 + fabsf(fish.vx));
        const float bank = -0.64f * tilt_.x + 0.16f * fish.facing * tilt_.y;
        const float angle = clamp(0.56f * course + bank, -0.50f, 0.50f);
        const GrowthStage shownStage = displayStage(i);
        const bool sparkling = shownStage == GrowthStage::SparklingAdult;
        if (sparkling || fish.transitionFor > 0) {
            const float tailX = fish.x - fish.facing * (fish.halfWidth + 5);
            const int count = fish.transitionFor > 0 ? 5 : 3;
            for (int bubble = 0; bubble < count; ++bubble) {
                const float phase = time_ * (1.8f + 0.12f * bubble) + i * 1.7f + bubble * 1.9f;
                const float distance = 7.0f + bubble * 8.0f;
                const int x = rounded(tailX - fish.facing * distance + sinf(phase) * 3);
                const int y = rounded(fish.y - bubble * 3 - fabsf(sinf(phase)) * 8);
                canvas.glyph(x - 2, y - 3, bubble % 2 ? '.' : 'o',
                             fish.transitionFor > 0 ? Glint : BrightBubble);
            }
        }
        if (fish.transitionFor > 0) {
            const float progress = 1 - fish.transitionFor / kGrowthTransitionSeconds;
            const float radius = fish.halfWidth * (0.75f + 0.55f * progress);
            for (int point = 0; point < 8; ++point) {
                const float phase = point * 0.785398f + progress * 0.65f;
                canvas.glyph(rounded(fish.x + cosf(phase) * radius) - 2,
                             rounded(fish.y + sinf(phase) * radius * 0.55f) - 3,
                             point % 2 ? '.' : '+', progress < 0.6f ? Gold : GoldDim);
            }
        }
        const Ink body = static_cast<Ink>(fish.body);
        const Ink fin = static_cast<Ink>(fish.fin);
        drawCreature(canvas, fish.x, fish.y, fish.facing, i % kFishStyleCount, fish.swimPhase,
                 angle, swimEffort(fish.vx, fish.vy), fish.biteTime > 0,
                 body, fin, shownStage, fish.transitionFor > 0, fish.species,
                 fish.transitionFor > 0 ? growthScale(fish.growthFromScale, fish.transitionFor) : 1.0f);
    }
    canvas.clipBelow(nullptr);

    // 掉落的鱼（画在水面之上，无裁剪）
    for (int i = 0; i < activeFish_; ++i) {
        const Fish& fish = fish_[i];
        if (fish.falling <= 0) continue;
        drawCreature(canvas, fish.x, fish.y, fish.facing, i % kFishStyleCount, fish.swimPhase,
                 0.0f, swimEffort(fish.vx, fish.vy), false,
                 static_cast<Ink>(fish.body), static_cast<Ink>(fish.fin),
                 displayStage(i), false, fish.species);
    }

    // 水花粒子（白色小水珠，密集）
    for (const SplashDrop& drop : splashes_) {
        if (drop.life == 0) continue;
        canvas.glyph(rounded(drop.x) - 2, rounded(drop.y) - 3, 'o', Foam);
    }

    if (event_.kind == AquariumEvent::Storm) {
        for (int rain = 0; rain < 18; ++rain) {
            const uint32_t hash = scatter(event_.seed + rain * 8467u);
            const int x = kLeft + 3 + hash % (kRight - kLeft - 9);
            const int bottom = surface[x] - 7;
            if (bottom < kTop) continue;
            const int span = bottom - kTop + 1;
            const int y = kTop + (rounded(event_.age * 42) + rain * 13) % span;
            canvas.glyph(x, y, event_.direction > 0 ? '\\' : '/', rain % 5 ? Crest : Foam);
        }
    }
    if (effect_.clapFor > 0) {
        const float progress = clamp(effect_.clapAge / fmaxf(0.01f, effect_.clapAge + effect_.clapFor), 0, 1);
        const int splashY = rounded(water_.surface(effect_.clapX));
        const int spread = 4 + static_cast<int>(effect_.clapVariant & 1) * 3;
        canvas.glyph(rounded(effect_.clapX) - spread, splashY - 7, '/', Crest);
        canvas.glyph(rounded(effect_.clapX) + spread, splashY - 7, '\\', Foam);
        if (effect_.clapStrength > 0.55f && progress < 0.55f) {
            canvas.glyph(rounded(effect_.clapX - 2), splashY - 11, '^', Foam);
        }
    }

    for (int x = kLeft + 2; x < kRight - 3; x += 6) {
        const float ripple = 1.65f * sinf(x * 0.047f + time_ * 1.25f) +
            0.75f * sinf(x * 0.102f - time_ * 1.6f);
        const int y = surface[x] + rounded(ripple);
        const float light = sinf(x * 0.114f - time_ * 1.37f);
        const bool fast = fabsf(water_.horizontal(x, surface[x])) > 43;
        const Ink water = light > 0.82f ? Foam : light > -0.6f ? Crest : Ripples;
        canvas.glyph(x, y - 4, light < -0.82f || (fast && x % 4 == 1) ? '-' : '~', water);
        if (light < 0.44f) canvas.glyph(x + 1, y + 3, '~', DeepWater);
        if (light > 0.86f) canvas.glyph(x + 2, y + 8, '.', Ripples);
    }
    for (const Pellet& pellet : pellets_) {
        if (pellet.state == PelletState::Dry || pellet.state == PelletState::Wet) {
            const bool wet = pellet.state == PelletState::Wet;
            const int x = rounded(pellet.x);
            const int y = rounded(pellet.y);
            const Ink ink = pellet.age < 19 ? Gold : GoldDim;
            // A larger, high-contrast 7x7 pellet.
            canvas.glyph(x - 5, y - 5, wet ? 'O' : '*', ink);
            canvas.glyph(x - 1, y - 1, '+', Foam);
        }
    }
    for (int index = 0; index < activeFish_; ++index) {
        const Bite& bite = bites_[index];
        if (bite.remaining <= 0) continue;
        const Fish& fish = fish_[index];
        const int mx = rounded(fish.x + fish.facing * fish.radius), my = rounded(fish.y);
        const int radius = bite.remaining > 0.09f ? 4 : 2;
        canvas.glyph(mx - 2, my - 3, '+', Foam);
        for (int d = 2; d <= radius; ++d) {
            canvas.glyph(mx + d, my - 3, '.', Gold);
            canvas.glyph(mx - d, my - 3, '.', Gold);
            canvas.glyph(mx - 2, my - 3 + d, '.', Gold);
            canvas.glyph(mx - 2, my - 3 - d, '.', Gold);
        }
    }
    if (scoop_.active) {
        // Overlay uses the same logical coordinates as the captured fish. The
        // normal status bar is drawn afterwards by the main renderer.
        canvas.clipBelow(nullptr);
        const Fish& caught=scoop_.fish;
        const float age=scoop_.age,tx=clamp(caught.x,40,kWidth-40);
        const float ty=clamp(caught.y,water_.surface(tx)+24,kFloor-26);
        const float enter=clamp(age/0.38f,0,1),inEase=enter*enter*(3-2*enter);
        const float lift=clamp((age-0.53f)/0.92f,0,1),outEase=lift*lift*(3-2*lift);
        const float nx=age<0.38f?mix(tx-38,tx,inEase):mix(tx,tx+18,outEase)+sinf(lift*8)*3;
        const float ny=age<0.38f?mix(-40,ty,inEase):mix(ty,-48,outEase);
        const int cx=rounded(nx),cy=rounded(ny),rx=31,ry=22;
        // Cream handle with a little pink bow; mint rim and open mesh.
        for(int d=-1;d<=1;++d)canvas.line(cx+22+d,cy-16,cx+46+d,cy-69,GoldDim);
        canvas.line(cx+22,cy-17,cx+46,cy-70,Glint);
        canvas.glyph(cx+28,cy-40,'<',Pink);canvas.glyph(cx+32,cy-40,'>',Coral);
        for(int y=-ry;y<=ry;++y)for(int x=-rx;x<=rx;++x){
            const float oval=float(x*x)/(rx*rx)+float(y*y)/(ry*ry);
            if(oval>1)continue;
            if(oval>0.85f)canvas.pixel(cx+x,cy+y,oval>0.95f?Mint:BrightBubble);
            else if((x+rx)%6==0||(y+ry)%6==0)canvas.pixel(cx+x,cy+y,FaintBubble);
        }
        const float tuck=clamp((age-0.38f)/0.15f,0,1);
        const float size=mix(1,fminf(1,18/fmaxf(1,caught.halfWidth)),tuck);
        const float fx=age<0.38f?caught.x:mix(caught.x,nx,tuck)+sinf(age*19)*1.3f;
        const float fy=age<0.38f?caught.y:mix(caught.y,ny,tuck)+cosf(age*17);
        drawCreature(canvas,fx,fy,caught.facing,scoop_.style,caught.swimPhase+age*9,
                 sinf(age*10)*0.12f,0.25f,false,static_cast<Ink>(caught.body),static_cast<Ink>(caught.fin),
                 scoop_.shown,false,caught.species,size);
        // Front rim, a tiny smiling net and droplets after lifting.
        for(int x=-rx+2;x<rx-1;++x){
            const int y=rounded(ry*sqrtf(fmaxf(0,1-float(x*x)/(rx*rx))));
            canvas.pixel(cx+x,cy+y,Mint);canvas.pixel(cx+x,cy+y+1,BrightBubble);
        }
        if(age>0.38f){
            canvas.pixel(cx-5,cy+ry-5,EyeShadow);canvas.pixel(cx+5,cy+ry-5,EyeShadow);
            canvas.pixel(cx-1,cy+ry-2,Pink);canvas.pixel(cx,cy+ry-1,Pink);canvas.pixel(cx+1,cy+ry-2,Pink);
        }
        if(age>0.53f){
            for(int drop=0;drop<6;++drop){
                const float t=fmodf(age*1.8f+drop*0.17f,1.0f);
                const int x=rounded(nx+(drop-2.5f)*7),y=rounded(ny+ry+5+t*24);
                canvas.pixel(x,y,Foam);canvas.pixel(x,y+1,BrightBubble);
                if(drop%2==0)canvas.pixel(x,y+2,BlueBubble);
            }
            const int surfaceY=rounded(water_.surface(tx));
            canvas.glyph(rounded(tx)-31,surfaceY-4,'~',Mint);
            canvas.glyph(rounded(tx)+24,surfaceY-4,'~',Crest);
            if(age<0.95f)canvas.glyph(cx-23,cy-30,'+',Glint);
        }
    }

}

}  // namespace aquarium
