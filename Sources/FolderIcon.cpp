// メニューのフォルダのアイコンを差し替える。CTRPF（ビルド済みのライブラリ）の Icon::DrawFolder を
// リンカーの --wrap で横取りして、この絵（15x15）を描く。Makefile の LDFLAGS を参照
#include <3ds.h>

#include "CTRPluginFramework/Graphics/Color.hpp"
#include "CTRPluginFramework/System/Vector.hpp"
#include "CTRPluginFrameworkImpl/Graphics/Renderer.hpp"

using namespace CTRPluginFramework;

namespace {
constexpr int kSize = 15;
// '.' = 透明。それ以外は下の色
const char *const kRows[kSize] = {
    "...............",
    "ABBBA..........",
    "BBBBBBBBBBBBBBD",
    "BBBBBBBBBBBBBBB",
    "...............",
    "BBBBBBBBBBBBBBB",
    "BBBBBBBBBBBBBBB",
    "BBBBBBBBBBBBBBB",
    "BBBBBBBBBBBBBBB",
    "BBBBBBBBBBBBBBB",
    "BBBBBBBBBBBBBBB",
    "BBBBBBBBBBBBBBB",
    "BBBBBBBBBBBBBBB",
    "EBBBBBBBBBBBBBF",
    "...............",
};

int DrawFolderIcon(int posX, int posY) {
    for (int y = 0; y < kSize; y++) {
        for (int x = 0; x < kSize; x++) {
            u8 r, g, b;
            switch (kRows[y][x]) {
                case 'A': r = 84; g = 129; b = 255; break;
                case 'B': r = 71; g = 120; b = 255; break;
                case 'D': r = 83; g = 129; b = 255; break;
                case 'E': r = 77; g = 125; b = 255; break;
                case 'F': r = 81; g = 128; b = 255; break;
                default: continue;
            }
            Renderer::DrawPixel(posX + x, posY + y, Color(r, g, b));
        }
    }
    return posX + kSize;
}
} // namespace

// CTRPluginFramework::Icon::DrawFolder(int, int)
extern "C" int __wrap__ZN18CTRPluginFramework4Icon10DrawFolderEii(int posX, int posY) {
    return DrawFolderIcon(posX, posY);
}
// CTRPluginFramework::Icon::DrawFolder(IntVector &)
extern "C" int __wrap__ZN18CTRPluginFramework4Icon10DrawFolderERNS_6VectorIiEE(IntVector &pos) {
    return DrawFolderIcon(pos.x, pos.y);
}
