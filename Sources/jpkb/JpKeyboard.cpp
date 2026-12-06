// 日本語キーボード（CTRPF の文字入力 = QWERTY レイアウトを置き換える。AR コードの名前・メモなど、CTRPF の文字入力は全部これになる）
// Snackworld.3gx の JpKeyboard を元に作り直した（50 音の並び・打つたびに出る候補・候補の一覧・学習・ネット変換・長押しで濁点など）
//
// ボタン
//   十字キー + A : キーを選んで押す（上の段より上へ行くと候補の欄）
//   B            : 一覧・長押しの選択を閉じる → 入力をやめる
//   X            : 1 文字消す（押しっぱなしで続けて消す）
//   Y            : 全部消す
//   L / R        : カーソルを左右に動かす
//   SELECT       : かな → カナ → 英数 → 記号
//   START        : 操作の説明
//   決定は右下の「決定」キー
// タッチ
//   かなを打つと、上の欄に変換の候補が出る。候補をタッチでその字にする（選んだ字は覚えて、次から先に出す。印付き）
//   候補の欄の ↓ : 候補の一覧（↑ で閉じる。指でなぞって送る）
//   候補を決めた直後の「消す」: 決める前のかなに戻る
//   印付きの候補を長押し: 覚えたのを消す
//   かなを長押し: 濁点・半濁点・小さい字を選ぶ（指をずらして離す）
//   Net : ネット変換（Wi-Fi。打ったかなを Google の変換に送る）
#include "CTRPluginFrameworkImpl/Menu/KeyboardImpl.hpp"
#include "CTRPluginFrameworkImpl/Preferences.hpp"
#include "CTRPluginFrameworkImpl/System/SystemImpl.hpp"
#include "CTRPluginFrameworkImpl/Graphics/Window.hpp"
#include "CTRPluginFramework/Menu/MessageBox.hpp"
#include "CTRPluginFramework/System/File.hpp"
#include "CTRPluginFramework/System/Process.hpp"
#include "CTRPluginFramework/System/Touch.hpp"
#include "CTRPluginFramework/Utils/Utils.hpp"

#include "JpIme.hpp"
#include "JpNet.hpp"

#include <algorithm>
#include <cstdlib>

namespace CTRPluginFramework
{
    using JpIme::U32;
    using JpIme::Cand;

    namespace
    {
        enum Action
        {
            A_TEXT = 0,
            A_BACKSPACE,
            A_DAKUTEN,
            A_HANDAKUTEN,
            A_SMALL,
            A_NET,
            A_CAPS,
            A_TAB,      // value = タブ番号
            A_LEFT,
            A_RIGHT,
            A_SPACE,
            A_ENTER,
        };

        struct JKey
        {
            IntRect     rect;
            std::string label;
            std::string text;
            int         action;
            int         value;
        };

        // 5 段 × 12 列。"BS" は 2 列分の消すキー
        const char *const kKana[5][12] = {
            {"わ", "ら", "や", "ま", "は", "な", "た", "さ", "か", "あ", "BS", ""},
            {"を", "り", "ゆ", "み", "ひ", "に", "ち", "し", "き", "い", "゛", "゜"},
            {"ん", "る", "よ", "む", "ふ", "ぬ", "つ", "す", "く", "う", "小", "NET"},
            {"ー", "れ", "「", "め", "へ", "ね", "て", "せ", "け", "え", "、", "。"},
            {"～", "ろ", "」", "も", "ほ", "の", "と", "そ", "こ", "お", "／", "？"},
        };
        const char *const kAlnum[5][12] = {
            {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "BS", ""},
            {"q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "!", "?"},
            {"a", "s", "d", "f", "g", "h", "j", "k", "l", "-", "&", "#"},
            {"z", "x", "c", "v", "b", "n", "m", ",", ".", "/", "+", "="},
            {"CAPS", "'", "\"", ":", ";", "(", ")", "@", "_", "*", "%", "~"},
        };
        const char *const kSymbol[5][12] = {
            {"！", "？", "＃", "＄", "％", "＆", "＊", "＠", "＋", "＝", "BS", ""},
            {"「", "」", "『", "』", "（", "）", "【", "】", "［", "］", "＜", "＞"},
            {"・", "…", "～", "ー", "―", "／", "＼", "｜", "：", "；", "、", "。"},
            {"←", "→", "↑", "↓", "○", "●", "◎", "△", "▲", "□", "■", "☆"},
            {"★", "♪", "※", "〒", "°", "±", "×", "÷", "￥", "＿", "＾", "空"},
        };
        const char *const kTabNames[4] = {"かな", "カナ", "英数", "記号"};

        // 画面の配置。CTRPF の元のキーボードと同じ (20,20)-(300,220) の中だけに描く
        // （外に描くと、キーボードを閉じたあとメニューの外側に残ってしまう）
        const IntRect kArea(20, 20, 280, 200);
        const int kBoxX = 22,   kBoxW = 276;
        const int kInputY = 22, kInputH = 18;
        const int kCandY = 41,  kCandH = 18, kMoreW = 18;
        const int kGridX = 22,  kGridY = 61, kKeyW = 23, kKeyH = 21;
        const int kBarY = 168,  kBarH = 22;
        const int kStatusY = 194;
        const int kListY = 61,  kListBottom = 190, kCellH = 21;

        // 色（青い画面）
        const Color kBg(14, 22, 46), kKey(30, 44, 88), kKeyOn(60, 112, 224), kKeyEdge(70, 90, 140);
        const Color kInputBg(6, 10, 24), kCandBg(20, 30, 62), kCandBox(38, 54, 104), kCandSel(60, 112, 224);
        const Color kText(235, 240, 255), kSub(150, 168, 210), kFocus(255, 210, 60), kMark(255, 140, 60), kNetText(130, 220, 255);
        const Color kPreBg(40, 56, 100);

        const char *const kLearnFile = "jp-learn.txt";

        int TextWidth(const std::string &s)
        {
            return static_cast<int>(Renderer::GetTextSize(s.c_str()));
        }

        void DrawText(const std::string &s, int x, int y, int limit, const Color &c)
        {
            int yy = y;
            Renderer::DrawSysString(s.c_str(), x, yy, limit, c);
        }

        void DrawCentered(const std::string &s, const IntRect &r, const Color &c)
        {
            int w = TextWidth(s);
            int x = r.leftTop.x + (r.size.x - w) / 2;
            int y = r.leftTop.y + (r.size.y - 16) / 2;
            DrawText(s, x, y, r.leftTop.x + r.size.x + 4, c);
        }

        bool ReadWholeFile(const std::string &path, std::string &out)
        {
            File f;
            if (File::Open(f, path, File::READ) != File::OPResult::SUCCESS)
                return false;
            u64 size = f.GetSize();
            if (size > 512 * 1024)
                return false;
            out.resize(static_cast<size_t>(size));
            bool ok = size == 0 || f.Read(&out[0], static_cast<u32>(size)) == 0;
            f.Close();
            return ok;
        }

        bool WriteWholeFile(const std::string &path, const std::string &data)
        {
            File f;
            if (File::Open(f, path, File::RWC | File::TRUNCATE) != File::OPResult::SUCCESS)
                return false;
            bool ok = data.empty() || f.Write(data.data(), static_cast<u32>(data.size())) == 0;
            f.Close();
            return ok;
        }

        // 変換辞書（kanji-list.txt）
        class DictFile : public JpIme::Reader
        {
        public:
            bool Open(void)
            {
                if (_tried)
                    return _ok;
                _tried = true;
                // 3gx と同じ場所（作業ディレクトリ）→ ゲームのプラグインの場所 → /luma/plugins
                const std::string tid = Utils::Format("/luma/plugins/%016llX/kanji-list.txt", static_cast<unsigned long long>(Process::GetTitleID()));
                const std::string paths[] = {"kanji-list.txt", tid, "/luma/plugins/kanji-list.txt"};
                for (const std::string &path : paths)
                {
                    if (File::Open(_file, path, File::READ) == File::OPResult::SUCCESS)
                    {
                        _size = static_cast<unsigned>(_file.GetSize());
                        _ok = _size > 0;
                        _status = _ok ? "" : "変換辞書 kanji-list.txt が空です";
                        return _ok;
                    }
                }
                _status = "変換辞書 kanji-list.txt がありません（「3gxを更新」で入ります）";
                return false;
            }
            unsigned Size(void) override { return _size; }
            unsigned ReadAt(unsigned off, char *buf, unsigned len) override
            {
                if (off >= _size)
                    return 0;
                if (len > _size - off)
                    len = _size - off;
                if (_file.Seek(off, File::SET) != 0 || _file.Read(buf, len) != 0)
                {
                    _status = "変換辞書を読めません";
                    return 0;
                }
                return len;
            }
            bool IsOk(void) const { return _ok; }
            const std::string &Status(void) const { return _status; }

        private:
            File        _file;
            unsigned    _size{0};
            bool        _tried{false};
            bool        _ok{false};
            std::string _status;
        };
    }

    class JpKeyboardUi
    {
    public:
        explicit JpKeyboardUi(KeyboardImpl &kb) : _kb(kb), _cached(_dict)
        {
            _text = JpIme::Decode(kb._userInput);
            if (_kb._max && _text.size() > _kb._max)
                _text.resize(_kb._max);
            _cursor = _text.size();
            _BuildKeys();
            _dict.Open();
            std::string learned;
            if (ReadWholeFile(kLearnFile, learned))
                _learn.Load(learned);
        }

        ~JpKeyboardUi()
        {
            _SaveLearning();
        }

        int Run(void)
        {
            Event           event;
            EventManager    manager(EventManager::EventGroups::GROUP_KEYS | EventManager::EventGroups::GROUP_TOUCH);

            while (true)
            {
                while (manager.PollEvent(event))
                {
                    int ret = _OnEvent(event);
                    if (ret != 1)
                        return ret;
                }
                _OnFrame();
                _Render();

                if (_done)
                {
                    _kb._userInput = JpIme::Encode(_text);
                    if (_kb._compare != nullptr && !_kb._compare(static_cast<void *>(&_kb._userInput), _kb._error))
                    {
                        _showError = true;
                        _done = false;
                        continue;
                    }
                    return 0;
                }
                if (SystemImpl::IsSleeping())
                    return -2;
            }
        }

    private:
        KeyboardImpl       &_kb;
        U32                 _text;
        size_t              _cursor{0};
        size_t              _viewStart{0};
        bool                _done{false};
        bool                _showError{false};
        Clock               _blink;

        // かな入力中の所（[_preStart, _preStart + _preLen)。入力中はカーソルがその終わり）
        size_t              _preStart{0};
        size_t              _preLen{0};
        // 候補を決めた直後（「消す」で決める前のかなに戻す）
        bool                _lastValid{false};
        size_t              _lastStart{0}, _lastLen{0};
        U32                 _lastReading;

        // キー
        int                 _tab{0};
        bool                _caps{false};
        std::vector<JKey>   _keys;
        int                 _focus{0};          // 十字キーで選んでいるキー
        bool                _focusCands{false}; // 十字キーで候補の欄を選んでいる

        // 候補
        std::vector<Cand>   _cands;
        int                 _candFocus{0};
        int                 _candScroll{0};
        bool                _listOpen{false};
        int                 _listScroll{0};
        std::vector<IntRect> _listCells;        // 一覧の中の位置（y は一覧の上から）
        int                 _listHeight{0};

        // タッチ
        int                 _touchKey{-1};
        int                 _touchCand{-1};     // 候補の欄の候補
        int                 _touchCell{-1};     // 一覧の候補
        bool                _touchMore{false};
        bool                _touchLong{false};  // 長押しを処理した
        bool                _dragging{false};
        int                 _touchX{0}, _touchY{0}, _touchStartY{0};
        Clock               _touchClock;
        bool                _bsRepeat{false};
        Clock               _bsClock;

        // 長押しの文字選び
        bool                _popup{false};
        U32                 _popupChars;
        std::vector<IntRect> _popupRects;
        int                 _popupSel{0};
        char32_t            _popupTyped{0};

        // X の押しっぱなし・十字キーの押しっぱなし
        bool                _xHeld{false};
        bool                _xRepeat{false};
        Clock               _xClock;
        Key                 _repeatKey{(Key)0};
        bool                _repeating{false};
        Clock               _repeatClock;

        // 状態の表示（しばらく出す）
        std::string         _status;
        bool                _statusBad{false};
        Clock               _statusClock;

        DictFile            _dict;
        JpIme::CachedReader _cached;
        JpIme::Learning     _learn;

        // ------------------------------------------------------------------
        // キーの組み立て
        // ------------------------------------------------------------------
        void _BuildKeys(void)
        {
            _keys.clear();
            const char *const (*grid)[12] = _tab == 2 ? kAlnum : (_tab == 3 ? kSymbol : kKana);

            for (int row = 0; row < 5; row++)
            {
                for (int col = 0; col < 12; col++)
                {
                    std::string label = grid[row][col];
                    if (label.empty())
                        continue;
                    JKey k;
                    k.rect = IntRect(kGridX + col * kKeyW, kGridY + row * kKeyH, kKeyW - 1, kKeyH - 1);
                    k.value = 0;
                    k.action = A_TEXT;
                    if (label == "BS")
                    {
                        k.rect.size.x = kKeyW * 2 - 1;
                        k.action = A_BACKSPACE;
                        label = "消す";
                    }
                    else if (label == "゛") k.action = A_DAKUTEN;
                    else if (label == "゜") k.action = A_HANDAKUTEN;
                    else if (label == "小") k.action = A_SMALL;
                    else if (label == "NET") { k.action = A_NET; label = "Net"; }
                    else if (label == "CAPS") { k.action = A_CAPS; label = "Aa"; }
                    else if (label == "空") k.text = "　";
                    else
                    {
                        if (_tab == 1)
                            label = JpIme::Encode(JpIme::ToKata(JpIme::Decode(label)));
                        if (_tab == 2 && _caps && label.size() == 1 && label[0] >= 'a' && label[0] <= 'z')
                            label[0] = label[0] - 'a' + 'A';
                        k.text = label;
                    }
                    k.label = label;
                    _keys.push_back(k);
                }
            }

            // 下の段: タブ ← → 空白 決定
            int x = kBoxX;
            for (int t = 0; t < 4; t++)
            {
                _keys.push_back({IntRect(x, kBarY, 33, kBarH), kTabNames[t], "", A_TAB, t});
                x += 34;
            }
            _keys.push_back({IntRect(x, kBarY, 25, kBarH), "←", "", A_LEFT, 0}); x += 26;
            _keys.push_back({IntRect(x, kBarY, 25, kBarH), "→", "", A_RIGHT, 0}); x += 26;
            _keys.push_back({IntRect(x, kBarY, 37, kBarH), "空白", "", A_SPACE, 0}); x += 38;
            _keys.push_back({IntRect(x, kBarY, kBoxX + kBoxW - x, kBarH), "決定", "", A_ENTER, 0});
            if (_focus >= static_cast<int>(_keys.size()))
                _focus = 0;
        }

        // ------------------------------------------------------------------
        // 編集
        // ------------------------------------------------------------------
        void _Status(const std::string &s, bool bad = false)
        {
            _status = s;
            _statusBad = bad;
            _statusClock.Restart();
        }

        bool _Room(size_t n)
        {
            if (_kb._max && _text.size() + n > _kb._max)
            {
                _Status(Utils::Format("%u 文字までです", static_cast<unsigned>(_kb._max)), true);
                return false;
            }
            return true;
        }

        U32 _Pre(void) const { return _text.substr(_preStart, _preLen); }

        void _Recompute(void)
        {
            _cands.clear();
            _candFocus = 0;
            _candScroll = 0;
            _listScroll = 0;
            if (_preLen == 0)
            {
                _listOpen = false;
                _focusCands = false;
                return;
            }
            _cands = JpIme::Candidates(_dict.IsOk() ? &_cached : nullptr, &_learn, _Pre());
            _LayoutList();
        }

        // かなの入力を、そのままの字で終える
        void _CommitPre(void)
        {
            if (_preLen == 0)
                return;
            _preLen = 0;
            _Recompute();
        }

        void _Choose(int index)
        {
            if (index < 0 || index >= static_cast<int>(_cands.size()) || _preLen == 0)
                return;
            const U32 word = _cands[index].text;
            const U32 reading = _Pre();
            if (_kb._max && _text.size() - _preLen + word.size() > _kb._max)
            {
                _Room(word.size() - _preLen);
                return;
            }
            _text.replace(_preStart, _preLen, word);
            _cursor = _preStart + word.size();
            if (word != reading)
                _learn.Learn(reading, word);
            _lastValid = true;
            _lastStart = _preStart;
            _lastLen = word.size();
            _lastReading = reading;
            _preLen = 0;
            _Recompute();
        }

        void _InsertKana(char32_t c)
        {
            if (!_Room(1))
                return;
            if (_preLen == 0)
                _preStart = _cursor;
            _text.insert(_cursor, 1, c);
            _cursor++;
            _preLen++;
            _lastValid = false;
            _Recompute();
        }

        void _InsertOther(const U32 &s)
        {
            _CommitPre();
            if (!_Room(s.size()))
                return;
            _text.insert(_cursor, s);
            _cursor += s.size();
            _lastValid = false;
            _showError = false;
        }

        void _InsertText(const std::string &utf8)
        {
            const U32 s = JpIme::Decode(utf8);
            if (s.size() == 1 && JpIme::IsKana(s[0]) && _tab < 2)
                _InsertKana(s[0]);
            else
                _InsertOther(s);
        }

        void _Backspace(void)
        {
            _showError = false;
            if (_preLen > 0)
            {
                _text.erase(_cursor - 1, 1);
                _cursor--;
                _preLen--;
                _Recompute();
                return;
            }
            if (_lastValid && _cursor == _lastStart + _lastLen)
            {
                // 決めた直後: 決める前のかなに戻す
                _text.replace(_lastStart, _lastLen, _lastReading);
                _preStart = _lastStart;
                _preLen = _lastReading.size();
                _cursor = _preStart + _preLen;
                _lastValid = false;
                _Recompute();
                return;
            }
            _lastValid = false;
            if (_cursor == 0)
                return;
            _text.erase(_cursor - 1, 1);
            _cursor--;
        }

        void _ClearAll(void)
        {
            _text.clear();
            _cursor = 0;
            _viewStart = 0;
            _preLen = 0;
            _lastValid = false;
            _Recompute();
        }

        // カーソルの前の 1 文字に濁点・半濁点・小文字を付け外しする
        void _ModifyPrev(char32_t (*fn)(char32_t))
        {
            if (_cursor == 0)
                return;
            char32_t r = fn(_text[_cursor - 1]);
            if (!r)
                return;
            _text[_cursor - 1] = r;
            _lastValid = false;
            if (_preLen > 0)
                _Recompute();
        }

        void _MoveCursor(int delta)
        {
            _CommitPre();
            _lastValid = false;
            if (delta < 0 && _cursor > 0) _cursor--;
            else if (delta > 0 && _cursor < _text.size()) _cursor++;
        }

        void _SetTab(int t)
        {
            _tab = (t + 4) % 4;
            if (_tab >= 2)
                _CommitPre();
            _BuildKeys();
        }

        void _Net(void)
        {
            if (_preLen == 0)
            {
                _Status("かなを打ってから Net を押してください", true);
                return;
            }
            _Status("ネット変換中…");
            _Render();   // 待っている間も「変換中」が見えるように
            std::vector<U32> words;
            std::string error;
            if (!JpNet::Convert(_Pre(), words, error))
            {
                _Status("ネット変換: " + error, true);
                return;
            }
            // ネットの候補を先頭に（同じ字があれば前に出す）
            std::vector<Cand> merged;
            for (const U32 &w : words)
            {
                Cand c;
                c.text = w;
                c.net = true;
                c.learned = _learn.Has(w);
                merged.push_back(c);
            }
            for (const Cand &c : _cands)
                if (std::find(words.begin(), words.end(), c.text) == words.end())
                    merged.push_back(c);
            _cands = merged;
            _candFocus = 0;
            _candScroll = 0;
            _LayoutList();
            _Status(Utils::Format("ネット変換: 候補 %u 個", static_cast<unsigned>(words.size())));
        }

        void _DoKey(const JKey &k)
        {
            switch (k.action)
            {
            case A_TEXT:       _InsertText(k.text); break;
            case A_BACKSPACE:  _Backspace(); break;
            case A_DAKUTEN:    _ModifyPrev(JpIme::ToggleDakuten); break;
            case A_HANDAKUTEN: _ModifyPrev(JpIme::ToggleHandakuten); break;
            case A_SMALL:      _ModifyPrev(JpIme::ToggleSmall); break;
            case A_NET:        _Net(); break;
            case A_CAPS:       _caps = !_caps; _BuildKeys(); break;
            case A_TAB:        _SetTab(k.value); break;
            case A_LEFT:       _MoveCursor(-1); break;
            case A_RIGHT:      _MoveCursor(1); break;
            case A_SPACE:      _InsertOther(_tab < 2 ? U"　" : U" "); break;
            case A_ENTER:      _CommitPre(); _done = true; break;
            }
        }

        // ------------------------------------------------------------------
        // 学習
        // ------------------------------------------------------------------
        void _SaveLearning(void)
        {
            if (!_learn.Dirty())
                return;
            if (WriteWholeFile(kLearnFile, _learn.Save()))
                _learn.ClearDirty();
        }

        void _AskForget(int index)
        {
            if (index < 0 || index >= static_cast<int>(_cands.size()) || !_cands[index].learned)
                return;
            const std::string word = JpIme::Encode(_cands[index].text);
            if (!(MessageBox("学習の削除", "「" + word + "」を覚えた候補から消しますか？\n消すと、次からは先に出なくなります。", DialogType::DialogYesNo))())
                return;
            _learn.Forget(_cands[index].text);
            _SaveLearning();
            const bool open = _listOpen;
            _Recompute();
            _listOpen = open && !_cands.empty();
            _Status("「" + word + "」を消しました");
        }

        // ------------------------------------------------------------------
        // 候補の一覧
        // ------------------------------------------------------------------
        void _LayoutList(void)
        {
            _listCells.clear();
            const int width = kBoxW - 8;   // 右はスクロールの印
            int x = 0, y = 0;
            for (const Cand &c : _cands)
            {
                int w = std::max(TextWidth(JpIme::Encode(c.text)) + 14, width / 4);
                if (w > width)
                    w = width;
                if (x > 0 && x + w > width)
                {
                    x = 0;
                    y += kCellH;
                }
                _listCells.push_back(IntRect(x, y, w - 2, kCellH - 2));
                x += w;
            }
            _listHeight = _cands.empty() ? 0 : y + kCellH;
        }

        int _ListView(void) const { return kListBottom - kListY; }

        void _ClampListScroll(void)
        {
            int maxScroll = std::max(0, _listHeight - _ListView());
            _listScroll = std::max(0, std::min(_listScroll, maxScroll));
        }

        int _CellAt(int x, int y) const
        {
            for (size_t i = 0; i < _listCells.size(); i++)
            {
                IntRect r = _listCells[i];
                r.leftTop.x += kBoxX;
                r.leftTop.y += kListY - _listScroll;
                if (r.leftTop.y + r.size.y <= kListY || r.leftTop.y >= kListBottom)
                    continue;
                if (r.Contains(x, y))
                    return static_cast<int>(i);
            }
            return -1;
        }

        void _ShowListFocus(void)
        {
            if (_candFocus < 0 || _candFocus >= static_cast<int>(_listCells.size()))
                return;
            const IntRect &r = _listCells[_candFocus];
            if (r.leftTop.y < _listScroll)
                _listScroll = r.leftTop.y;
            if (r.leftTop.y + kCellH > _listScroll + _ListView())
                _listScroll = r.leftTop.y + kCellH - _ListView();
            _ClampListScroll();
        }

        // 一覧で上下に動かす（同じ横位置に近い候補へ）
        void _ListMove(int dy)
        {
            if (_listCells.empty())
                return;
            const IntRect &cur = _listCells[_candFocus];
            const int cx = cur.leftTop.x + cur.size.x / 2, ty = cur.leftTop.y + dy * kCellH;
            int best = -1, bestD = 1 << 30;
            for (size_t i = 0; i < _listCells.size(); i++)
            {
                if (_listCells[i].leftTop.y != ty)
                    continue;
                int d = std::abs(_listCells[i].leftTop.x + _listCells[i].size.x / 2 - cx);
                if (d < bestD) { bestD = d; best = static_cast<int>(i); }
            }
            if (best >= 0)
                _candFocus = best;
            _ShowListFocus();
        }

        // 候補の欄で、今の候補が見えるように
        void _ShowBarFocus(void)
        {
            if (_candFocus < _candScroll)
                _candScroll = _candFocus;
            while (_candScroll < _candFocus)
            {
                int pos = kBoxX + 2;
                bool visible = false;
                for (int i = _candScroll; i < static_cast<int>(_cands.size()); i++)
                {
                    int w = TextWidth(JpIme::Encode(_cands[i].text)) + 10;
                    if (pos + w > kBoxX + kBoxW - kMoreW)
                        break;
                    if (i == _candFocus)
                        visible = true;
                    pos += w + 2;
                }
                if (visible)
                    break;
                _candScroll++;
            }
        }

        int _BarCandAt(int x) const
        {
            int pos = kBoxX + 2;
            for (int i = _candScroll; i < static_cast<int>(_cands.size()); i++)
            {
                int w = TextWidth(JpIme::Encode(_cands[i].text)) + 10;
                if (pos + w > kBoxX + kBoxW - kMoreW)
                    return -1;
                if (x >= pos && x < pos + w)
                    return i;
                pos += w + 2;
            }
            return -1;
        }

        // ------------------------------------------------------------------
        // 十字キーでキーを選ぶ
        // ------------------------------------------------------------------
        void _MoveFocus(int dx, int dy)
        {
            if (_focusCands)
            {
                if (dy > 0) { _focusCands = false; return; }
                if (dx != 0 && !_cands.empty())
                {
                    _candFocus = std::max(0, std::min(static_cast<int>(_cands.size()) - 1, _candFocus + dx));
                    _ShowBarFocus();
                }
                return;
            }
            const IntRect &cur = _keys[_focus].rect;
            const int cx = cur.leftTop.x + cur.size.x / 2, cy = cur.leftTop.y + cur.size.y / 2;
            int best = -1, bestScore = 1 << 30;
            for (size_t i = 0; i < _keys.size(); i++)
            {
                const IntRect &r = _keys[i].rect;
                int ox = r.leftTop.x + r.size.x / 2 - cx, oy = r.leftTop.y + r.size.y / 2 - cy;
                int along = ox * dx + oy * dy, across = std::abs(dx ? oy : ox);
                if (along <= 0)
                    continue;
                int score = along + across * 3;
                if (score < bestScore) { bestScore = score; best = static_cast<int>(i); }
            }
            if (best >= 0)
                _focus = best;
            else if (dy < 0 && !_cands.empty())
            {
                _focusCands = true;   // 一番上の段より上: 候補の欄
                _candFocus = _candScroll;
            }
        }

        // ------------------------------------------------------------------
        // 長押しの文字選び
        // ------------------------------------------------------------------
        void _OpenPopup(const JKey &k)
        {
            const U32 typed = JpIme::Decode(k.text);
            if (typed.size() != 1 || _cursor == 0 || _text[_cursor - 1] != typed[0])
                return;
            _popupChars = JpIme::Variants(typed[0]);
            if (_popupChars.size() < 2)
                return;
            _popupTyped = typed[0];
            _popupRects.clear();
            const int w = 26, h = 24, n = static_cast<int>(_popupChars.size());
            int x = k.rect.leftTop.x + k.rect.size.x / 2 - n * w / 2;
            x = std::max(kArea.leftTop.x + 2, std::min(x, kArea.leftTop.x + kArea.size.x - 2 - n * w));
            int y = k.rect.leftTop.y - h - 4;
            if (y < kArea.leftTop.y + 2)
                y = k.rect.leftTop.y + k.rect.size.y + 4;
            for (int i = 0; i < n; i++)
                _popupRects.push_back(IntRect(x + i * w, y, w - 2, h));
            _popupSel = 0;
            _popup = true;
        }

        void _PopupTouch(int x, int y)
        {
            for (size_t i = 0; i < _popupRects.size(); i++)
            {
                IntRect r = _popupRects[i];
                // 指が少しずれても選べるように、上下は広めに
                r.leftTop.y -= 12;
                r.size.y += 24;
                if (r.Contains(x, y))
                {
                    _popupSel = static_cast<int>(i);
                    return;
                }
            }
        }

        void _ClosePopup(bool apply)
        {
            if (apply && _popupSel > 0 && _cursor > 0 && _text[_cursor - 1] == _popupTyped)
            {
                _text[_cursor - 1] = _popupChars[_popupSel];
                if (_preLen > 0)
                    _Recompute();
            }
            _popup = false;
        }

        // ------------------------------------------------------------------
        // 入力欄のタッチ
        // ------------------------------------------------------------------
        void _TouchInput(int x)
        {
            _CommitPre();
            _lastValid = false;
            int pos = kBoxX + 3;
            size_t i = _viewStart;
            for (; i < _text.size(); i++)
            {
                int w = TextWidth(JpIme::Encode(_text[i]));
                if (x < pos + w / 2)
                    break;
                pos += w;
            }
            _cursor = i;
        }

        void _Help(void)
        {
            MessageBox("ボタンの操作（1/2）",
                       "十字キー + A : キーを選んで押す\n"
                       "B : 候補の一覧を閉じる／入力をやめる\n"
                       "X : 1 文字消す（押しっぱなしで続けて消す）\n"
                       "Y : 全部消す\n"
                       "L / R : カーソルを左右に動かす\n"
                       "SELECT : かな → カナ → 英数 → 記号\n"
                       "START : この説明\n"
                       "決めるときは右下の「決定」")();
            MessageBox("タッチの操作（2/2）",
                       "候補をタッチ : その字にする\n"
                       "↓ : 候補の一覧（↑ で閉じる）\n"
                       "決めた直後の「消す」: かなに戻る\n"
                       "印の付いた候補を長押し : 覚えたのを消す\n"
                       "かなを長押し : ゛ ゜ 小さい字を選ぶ\n"
                       "Net : ネット変換（Wi-Fi）")();
        }

        // ------------------------------------------------------------------
        // イベント（1 = 続ける、0 = 決定、-1 = やめる）
        // ------------------------------------------------------------------
        int _OnEvent(Event &event)
        {
            if (event.type == Event::KeyPressed)
            {
                Key key = event.key.code;
                if (_popup)
                {
                    if (key == Key::B) _ClosePopup(false);
                    return 1;
                }
                switch (key)
                {
                case Key::A:
                    if (_listOpen) _Choose(_candFocus);
                    else if (_focusCands) _Choose(_candFocus);
                    else if (_focus >= 0 && _focus < static_cast<int>(_keys.size()))
                    {
                        JKey k = _keys[_focus];
                        _DoKey(k);
                    }
                    break;
                case Key::B:
                    if (_listOpen) _listOpen = false;
                    else if (_focusCands) _focusCands = false;
                    else if (_kb._canAbort) return -1;
                    break;
                case Key::X:
                    _Backspace();
                    _xHeld = true;
                    _xRepeat = false;
                    _xClock.Restart();
                    break;
                case Key::Y:
                    _ClearAll();
                    break;
                case Key::L:
                case Key::R:
                    _MoveCursor(key == Key::L ? -1 : 1);
                    _repeatKey = key;
                    _repeating = false;
                    _repeatClock.Restart();
                    break;
                case Key::Select:
                    _SetTab(_tab + 1);
                    break;
                case Key::Start:
                    _Help();
                    break;
                case Key::DPadUp:
                case Key::DPadDown:
                case Key::DPadLeft:
                case Key::DPadRight:
                {
                    const int dx = key == Key::DPadLeft ? -1 : key == Key::DPadRight ? 1 : 0;
                    const int dy = key == Key::DPadUp ? -1 : key == Key::DPadDown ? 1 : 0;
                    if (_listOpen)
                    {
                        if (dy) _ListMove(dy);
                        else
                        {
                            _candFocus = std::max(0, std::min(static_cast<int>(_cands.size()) - 1, _candFocus + dx));
                            _ShowListFocus();
                        }
                    }
                    else
                        _MoveFocus(dx, dy);
                    _repeatKey = key;
                    _repeating = false;
                    _repeatClock.Restart();
                    break;
                }
                default:
                    break;
                }
                _blink.Restart();
            }
            else if (event.type == Event::KeyReleased)
            {
                if (event.key.code == Key::X)
                    _xHeld = false;
                if (event.key.code == _repeatKey)
                    _repeatKey = (Key)0;
            }
            else if (event.type == Event::TouchBegan)
            {
                const int x = event.touch.x, y = event.touch.y;
                _touchX = x;
                _touchY = _touchStartY = y;
                _touchKey = _touchCand = _touchCell = -1;
                _touchMore = _touchLong = _dragging = false;
                _touchClock.Restart();
                if (_popup)
                    return 1;
                if (y >= kInputY && y < kInputY + kInputH)
                {
                    _TouchInput(x);
                }
                else if (y >= kCandY && y < kCandY + kCandH)
                {
                    if (x >= kBoxX + kBoxW - kMoreW)
                        _touchMore = true;
                    else if (!_listOpen)
                        _touchCand = _BarCandAt(x);
                }
                else if (_listOpen)
                {
                    if (y >= kListY && y < kListBottom)
                        _touchCell = _CellAt(x, y);
                }
                else
                {
                    for (size_t i = 0; i < _keys.size(); i++)
                    {
                        if (_keys[i].rect.Contains(x, y))
                        {
                            _touchKey = static_cast<int>(i);
                            _focus = _touchKey;
                            _focusCands = false;
                            JKey k = _keys[i];   // _BuildKeys で作り直されることがあるのでコピー
                            _DoKey(k);
                            if (k.action == A_BACKSPACE)
                            {
                                _bsClock.Restart();
                                _bsRepeat = false;
                            }
                            break;
                        }
                    }
                }
                _blink.Restart();
            }
            else if (event.type == Event::TouchMoved)
            {
                const int x = event.touch.x, y = event.touch.y;
                if (_popup)
                    _PopupTouch(x, y);
                else if (_listOpen && (_touchCell >= 0 || (_touchStartY >= kListY && _touchStartY < kListBottom)))
                {
                    if (!_dragging && std::abs(y - _touchStartY) > 6)
                        _dragging = true;
                    if (_dragging)
                    {
                        _listScroll -= y - _touchY;
                        _ClampListScroll();
                    }
                }
                _touchX = x;
                _touchY = y;
            }
            else if (event.type == Event::TouchEnded)
            {
                if (_popup)
                    _ClosePopup(true);
                else if (!_touchLong && !_dragging)
                {
                    if (_touchMore)
                    {
                        _listOpen = !_listOpen && !_cands.empty();
                        if (_listOpen) { _candFocus = 0; _listScroll = 0; }
                    }
                    else if (_touchCand >= 0 && _BarCandAt(_touchX) == _touchCand && _touchY >= kCandY && _touchY < kCandY + kCandH)
                        _Choose(_touchCand);
                    else if (_touchCell >= 0 && _CellAt(_touchX, _touchY) == _touchCell)
                        _Choose(_touchCell);
                }
                _touchKey = _touchCand = _touchCell = -1;
                _touchMore = _dragging = false;
            }
            return 1;
        }

        void _OnFrame(void)
        {
            // 長押し
            if (Touch::IsDown() && !_touchLong && !_dragging && !_popup)
            {
                if (_touchKey >= 0 && _touchKey < static_cast<int>(_keys.size()) && _keys[_touchKey].action == A_TEXT
                    && _touchClock.HasTimePassed(Milliseconds(450)))
                {
                    _touchLong = true;
                    _OpenPopup(_keys[_touchKey]);
                    if (_popup)
                        _PopupTouch(_touchX, _touchY);
                }
                else if ((_touchCand >= 0 || _touchCell >= 0) && _touchClock.HasTimePassed(Milliseconds(600)))
                {
                    _touchLong = true;
                    _AskForget(_touchCand >= 0 ? _touchCand : _touchCell);
                    _touchCand = _touchCell = -1;
                }
            }
            // 消すキーの押しっぱなし
            if (_touchKey >= 0 && _touchKey < static_cast<int>(_keys.size()) && _keys[_touchKey].action == A_BACKSPACE && Touch::IsDown())
            {
                Time wait = _bsRepeat ? Milliseconds(60) : Milliseconds(450);
                if (_bsClock.HasTimePassed(wait))
                {
                    _Backspace();
                    _bsRepeat = true;
                    _bsClock.Restart();
                }
            }
            // X の押しっぱなし
            if (_xHeld)
            {
                Time wait = _xRepeat ? Milliseconds(60) : Milliseconds(450);
                if (_xClock.HasTimePassed(wait))
                {
                    _Backspace();
                    _xRepeat = true;
                    _xClock.Restart();
                }
            }
            // 十字キー・L/R の押しっぱなし
            if (_repeatKey != (Key)0)
            {
                Time wait = _repeating ? Milliseconds(90) : Milliseconds(400);
                if (_repeatClock.HasTimePassed(wait))
                {
                    if (_repeatKey == Key::L || _repeatKey == Key::R)
                        _MoveCursor(_repeatKey == Key::L ? -1 : 1);
                    else
                    {
                        const int dx = _repeatKey == Key::DPadLeft ? -1 : _repeatKey == Key::DPadRight ? 1 : 0;
                        const int dy = _repeatKey == Key::DPadUp ? -1 : _repeatKey == Key::DPadDown ? 1 : 0;
                        if (_listOpen && dy) _ListMove(dy);
                        else if (!_listOpen) _MoveFocus(dx, dy);
                    }
                    _repeating = true;
                    _repeatClock.Restart();
                    _blink.Restart();
                }
            }
            if (_blink.HasTimePassed(Seconds(1.f)))
                _blink.Restart();
        }

        // ------------------------------------------------------------------
        // 描画
        // ------------------------------------------------------------------
        void _Render(void)
        {
            if (_kb.DisplayTopScreen)
                _RenderTop();
            _RenderBottom();
            Renderer::EndFrame();
        }

        void _RenderTop(void)
        {
            static IntRect  background(30, 20, 340, 200);
            int posX = background.leftTop.x + 5;
            int posY = background.leftTop.y + 5;
            int maxX = background.leftTop.x + background.size.x;

            Renderer::SetTarget(TOP);
            Window::TopWindow.Draw();

            const Color &text = Preferences::Settings.MainTextColor;
            if (!_kb._text.empty())
            {
                Renderer::DrawSysStringReturn(reinterpret_cast<const u8 *>(_kb._text.c_str()), posX, posY, maxX, text, 150);
                posY += 4;
            }
            if (_showError && !_kb._error.empty())
                Renderer::DrawSysStringReturn(reinterpret_cast<const u8 *>(_kb._error.c_str()), posX, posY, maxX, Color::Red, 190);
            int y = 200;
            DrawText("START: 操作の説明", posX, y, maxX, Color::Gray);
        }

        void _RenderBottom(void)
        {
            Renderer::SetTarget(BOTTOM);
            Renderer::DrawRect(kArea, kBg);

            _RenderInput();
            _RenderCandidates();
            if (_listOpen)
                _RenderList();
            else
                _RenderKeys();
            if (_popup)
                _RenderPopup();

            // 状態の行
            std::string line;
            Color color = kSub;
            if (!_status.empty() && !_statusClock.HasTimePassed(Seconds(4.f)))
            {
                line = _status;
                color = _statusBad ? kMark : kText;
            }
            else if (!_dict.Status().empty())
            {
                line = _dict.Status();
                color = kMark;
            }
            else
                line = "START:説明  SELECT:かな/カナ/英数/記号";
            DrawText(line, kBoxX, kStatusY, kBoxX + kBoxW, color);
        }

        void _RenderKeys(void)
        {
            for (size_t i = 0; i < _keys.size(); i++)
            {
                const JKey &k = _keys[i];
                bool on = static_cast<int>(i) == _touchKey
                       || (k.action == A_TAB && k.value == _tab)
                       || (k.action == A_CAPS && _caps);
                Renderer::DrawRect(k.rect, on ? kKeyOn : kKey);
                Renderer::DrawRect(k.rect, kKeyEdge, false);
                DrawCentered(k.label, k.rect, kText);
                if (static_cast<int>(i) == _focus && !_focusCands)
                {
                    IntRect r(k.rect.leftTop.x - 1, k.rect.leftTop.y - 1, k.rect.size.x + 2, k.rect.size.y + 2);
                    Renderer::DrawRect(r, kFocus, false);
                }
            }
        }

        void _RenderPopup(void)
        {
            for (size_t i = 0; i < _popupRects.size(); i++)
            {
                const IntRect &r = _popupRects[i];
                bool sel = static_cast<int>(i) == _popupSel;
                Renderer::DrawRect(r, sel ? kKeyOn : kCandBox);
                Renderer::DrawRect(r, kFocus, false);
                DrawCentered(JpIme::Encode(_popupChars[i]), r, kText);
            }
        }

        void _RenderInput(void)
        {
            IntRect box(kBoxX, kInputY, kBoxW, kInputH);
            Renderer::DrawRect(box, kInputBg);
            Renderer::DrawRect(box, kKeyEdge, false);

            const int left = kBoxX + 3, right = kBoxX + kBoxW - 3;
            std::vector<int> widths(_text.size());
            for (size_t i = 0; i < _text.size(); i++)
                widths[i] = TextWidth(JpIme::Encode(_text[i]));

            // カーソルが見えるように表示の始まりを動かす
            if (_viewStart > _cursor)
                _viewStart = _cursor;
            while (true)
            {
                int w = 0;
                for (size_t i = _viewStart; i < _cursor; i++)
                    w += widths[i];
                if (left + w <= right - 2 || _viewStart >= _cursor)
                    break;
                _viewStart++;
            }

            int x = left, cursorX = left;
            for (size_t i = _viewStart; i < _text.size(); i++)
            {
                if (x + widths[i] > right)
                    break;
                const bool pre = _preLen > 0 && i >= _preStart && i < _preStart + _preLen;
                if (pre)
                {
                    Renderer::DrawRect(IntRect(x, kInputY + 2, widths[i], kInputH - 4), kPreBg);
                    Renderer::DrawLine(x, kInputY + kInputH - 3, widths[i], kText, 1);
                }
                DrawText(JpIme::Encode(_text[i]), x, kInputY + 1, right + 20, kText);
                if (i + 1 == _cursor)
                    cursorX = x + widths[i];
                x += widths[i];
            }
            if (_cursor == _viewStart)
                cursorX = left;
            if (_blink.GetElapsedTime() < Seconds(0.5f))
                Renderer::DrawLine(cursorX, kInputY + 2, 1, kFocus, kInputH - 4);
        }

        void _DrawCand(const Cand &c, const IntRect &r, bool sel)
        {
            Renderer::DrawRect(r, sel ? kCandSel : kCandBox);
            DrawCentered(JpIme::Encode(c.text), r, c.net ? kNetText : kText);
            if (c.learned)   // 覚えた候補の印（右上の点）
                Renderer::DrawRect(IntRect(r.leftTop.x + r.size.x - 4, r.leftTop.y + 1, 3, 3), kMark);
        }

        void _RenderCandidates(void)
        {
            IntRect box(kBoxX, kCandY, kBoxW, kCandH);
            Renderer::DrawRect(box, kCandBg);
            if (_cands.empty())
            {
                if (_preLen == 0)
                    DrawText(_tab < 2 ? "かなを打つと変換の候補が出ます" : "", kBoxX + 4, kCandY + 1, kBoxX + kBoxW, kSub);
                return;
            }
            // 右端: 一覧を開く／閉じる
            IntRect more(kBoxX + kBoxW - kMoreW, kCandY, kMoreW, kCandH);
            Renderer::DrawRect(more, _touchMore ? kKeyOn : kKey);
            DrawCentered(_listOpen ? "↑" : "↓", more, kText);
            if (_listOpen)
            {
                DrawText(Utils::Format("候補 %u 個", static_cast<unsigned>(_cands.size())), kBoxX + 4, kCandY + 1, kBoxX + kBoxW - kMoreW, kSub);
                return;
            }
            if (_focusCands)
                _ShowBarFocus();
            int pos = kBoxX + 2;
            for (int i = _candScroll; i < static_cast<int>(_cands.size()); i++)
            {
                int w = TextWidth(JpIme::Encode(_cands[i].text)) + 10;
                if (pos + w > kBoxX + kBoxW - kMoreW)
                    break;
                IntRect r(pos, kCandY + 1, w, kCandH - 2);
                _DrawCand(_cands[i], r, i == _touchCand || (_focusCands && i == _candFocus));
                if (_focusCands && i == _candFocus)
                    Renderer::DrawRect(r, kFocus, false);
                pos += w + 2;
            }
        }

        void _RenderList(void)
        {
            IntRect area(kBoxX, kListY, kBoxW, kListBottom - kListY);
            Renderer::DrawRect(area, kCandBg);
            for (size_t i = 0; i < _listCells.size(); i++)
            {
                IntRect r = _listCells[i];
                r.leftTop.x += kBoxX + 1;
                r.leftTop.y += kListY - _listScroll;
                if (r.leftTop.y < kListY || r.leftTop.y + r.size.y > kListBottom)
                    continue;   // はみ出す行は描かない（枠の外に残らないように）
                const bool sel = static_cast<int>(i) == _touchCell || static_cast<int>(i) == _candFocus;
                _DrawCand(_cands[i], r, sel);
            }
            // スクロールの印
            const int view = _ListView();
            if (_listHeight > view)
            {
                int barH = std::max(10, view * view / _listHeight);
                int barY = kListY + (view - barH) * _listScroll / std::max(1, _listHeight - view);
                Renderer::DrawRect(IntRect(kBoxX + kBoxW - 5, kListY, 4, view), kKey);
                Renderer::DrawRect(IntRect(kBoxX + kBoxW - 5, barY, 4, barH), kSub);
            }
        }
    };

    int KeyboardImpl::_RunJapanese(void)
    {
        JpKeyboardUi ui(*this);
        return ui.Run();
    }
}
