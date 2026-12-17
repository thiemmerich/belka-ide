#include "terminal/terminalscreen.h"

#include <QByteArray>
#include <QChar>
#include <QString>

#include <vterm.h>

#include <algorithm>
#include <cstddef>
#include <deque>
#include <utility>
#include <vector>

namespace belka::terminal {

namespace {

using Row = std::vector<VTermScreenCell>;

constexpr uint32_t kWideContinuation = 0xFFFFFFFFu;

VTermScreenCell blankCell()
{
    VTermScreenCell cell {};
    cell.width = 1;
    return cell;
}

bool isContinuation(const VTermScreenCell& cell)
{
    return cell.width == 0 || cell.chars[0] == kWideContinuation;
}

QString cellText(const VTermScreenCell& cell)
{
    QString text;
    if (cell.chars[0] == 0) {
        text += QLatin1Char(' ');
        return text;
    }
    for (const uint32_t codepoint : cell.chars) {
        if (codepoint == 0) {
            break;
        }
        text += QChar::fromUcs4(codepoint);
    }
    return text;
}

QString rowText(const Row& row)
{
    QString text;
    for (const auto& cell : row) {
        if (!isContinuation(cell)) {
            text += cellText(cell);
        }
    }
    while (text.endsWith(QLatin1Char(' '))) {
        text.chop(1);
    }
    return text;
}

Row screenRow(const VTermScreen* screen, int row, int cols)
{
    Row cells(static_cast<std::size_t>(cols));
    for (int col = 0; col < cols; ++col) {
        VTermScreenCell cell {};
        vterm_screen_get_cell(screen, VTermPos {row, col}, &cell);
        cells[static_cast<std::size_t>(col)] = cell;
    }
    return cells;
}

void appendColor(QByteArray& params, const VTermColor& color, bool foreground)
{
    if (foreground ? VTERM_COLOR_IS_DEFAULT_FG(&color) : VTERM_COLOR_IS_DEFAULT_BG(&color)) {
        return;
    }
    const char* base = foreground ? "38" : "48";
    if (VTERM_COLOR_IS_INDEXED(&color)) {
        params.append(";").append(base).append(";5;").append(QByteArray::number(color.indexed.idx));
    } else {
        params.append(";").append(base).append(";2;")
            .append(QByteArray::number(color.rgb.red)).append(';')
            .append(QByteArray::number(color.rgb.green)).append(';')
            .append(QByteArray::number(color.rgb.blue));
    }
}

QByteArray sgrParams(const VTermScreenCell& cell)
{
    QByteArray params("0");
    if (cell.attrs.bold) {
        params.append(";1");
    }
    if (cell.attrs.italic) {
        params.append(";3");
    }
    if (cell.attrs.underline) {
        params.append(";4");
    }
    if (cell.attrs.reverse) {
        params.append(";7");
    }
    appendColor(params, cell.fg, true);
    appendColor(params, cell.bg, false);
    return params;
}

bool isBlank(const VTermScreenCell& cell)
{
    const bool plainSpace = cell.chars[0] == 0 || (cell.chars[0] == U' ' && cell.chars[1] == 0);
    return plainSpace && sgrParams(cell) == "0";
}

void appendRow(QByteArray& out, QByteArray& activeSgr, const Row& row, int cols)
{
    const auto count = std::min(row.size(), static_cast<std::size_t>(cols));
    std::size_t last = 0;
    bool hasContent = false;
    for (std::size_t col = 0; col < count; ++col) {
        if (!isContinuation(row[col]) && !isBlank(row[col])) {
            last = col;
            hasContent = true;
        }
    }
    if (!hasContent) {
        return;
    }
    for (std::size_t col = 0; col <= last; ++col) {
        const auto& cell = row[col];
        if (isContinuation(cell)) {
            continue;
        }
        const QByteArray sgr = sgrParams(cell);
        if (sgr != activeSgr) {
            out.append("\x1b[").append(sgr).append('m');
            activeSgr = sgr;
        }
        out.append(cellText(cell).toUtf8());
    }
}

}

struct TerminalScreen::Private {
    enum class Scan { Ground, Escape, Csi };

    VTerm* vt = nullptr;
    VTermScreen* screen = nullptr;
    int rows = 24;
    int cols = 80;
    std::size_t scrollbackLimit = 5000;
    std::deque<Row> scrollback;
    QString title;
    QByteArray titleBuffer;
    bool altScreen = false;
    bool cursorVisible = true;
    int mouseMode = VTERM_PROP_MOUSE_NONE;
    bool appCursor = false;
    bool bracketedPaste = false;
    bool sgrMouse = false;
    bool focusReport = false;
    QByteArray output;

    Scan scan = Scan::Ground;
    bool csiPrivate = false;
    bool csiDigits = false;
    int csiValue = 0;
    std::vector<int> csiParams;

    void resetCsi()
    {
        csiPrivate = false;
        csiDigits = false;
        csiValue = 0;
        csiParams.clear();
    }

    void setPrivateMode(int mode, bool on)
    {
        if (mode == 1) {
            appCursor = on;
        } else if (mode == 1004) {
            focusReport = on;
        } else if (mode == 1006) {
            sgrMouse = on;
        } else if (mode == 2004) {
            bracketedPaste = on;
        }
    }

    void scanModes(const QByteArray& bytes)
    {
        for (const char ch : bytes) {
            const auto byte = static_cast<unsigned char>(ch);
            switch (scan) {
            case Scan::Ground:
                if (byte == 0x1b) {
                    scan = Scan::Escape;
                }
                break;
            case Scan::Escape:
                if (byte == '[') {
                    resetCsi();
                    scan = Scan::Csi;
                } else if (byte != 0x1b) {
                    scan = Scan::Ground;
                }
                break;
            case Scan::Csi:
                if (byte == 0x1b) {
                    scan = Scan::Escape;
                } else if (byte == '?' && !csiPrivate && !csiDigits && csiParams.empty()) {
                    csiPrivate = true;
                } else if (byte >= '0' && byte <= '9') {
                    csiDigits = true;
                    csiValue = std::min(csiValue * 10 + (byte - '0'), 1000000);
                } else if (byte == ';') {
                    csiParams.push_back(csiValue);
                    csiValue = 0;
                    csiDigits = false;
                } else if (byte >= 0x40 && byte <= 0x7e) {
                    if (csiPrivate && (byte == 'h' || byte == 'l')) {
                        if (csiDigits) {
                            csiParams.push_back(csiValue);
                        }
                        for (const int mode : csiParams) {
                            setPrivateMode(mode, byte == 'h');
                        }
                    }
                    scan = Scan::Ground;
                }
                break;
            }
        }
    }
};

TerminalScreen::TerminalScreen(QSize cells, int scrollbackLimit) : d(std::make_unique<Private>())
{
    d->rows = std::max(1, cells.height());
    d->cols = std::max(1, cells.width());
    d->scrollbackLimit = static_cast<std::size_t>(std::max(0, scrollbackLimit));

    static const VTermScreenCallbacks callbacks {
        .damage = [](VTermRect, void*) -> int { return 1; },
        .moverect = [](VTermRect, VTermRect, void*) -> int { return 1; },
        .movecursor = [](VTermPos, VTermPos, int, void*) -> int { return 1; },
        .settermprop = [](VTermProp prop, VTermValue* val, void* user) -> int {
            auto& state = *static_cast<Private*>(user);
            switch (prop) {
            case VTERM_PROP_TITLE: {
                const VTermStringFragment& fragment = val->string;
                if (fragment.initial) {
                    state.titleBuffer.clear();
                }
                state.titleBuffer.append(fragment.str, static_cast<qsizetype>(fragment.len));
                if (fragment.final) {
                    state.title = QString::fromUtf8(state.titleBuffer);
                }
                break;
            }
            case VTERM_PROP_ALTSCREEN:
                state.altScreen = val->boolean != 0;
                break;
            case VTERM_PROP_CURSORVISIBLE:
                state.cursorVisible = val->boolean != 0;
                break;
            case VTERM_PROP_MOUSE:
                state.mouseMode = val->number;
                break;
            default:
                break;
            }
            return 1;
        },
        .bell = nullptr,
        .resize = nullptr,
        .sb_pushline = [](int cols, const VTermScreenCell* cells, void* user) -> int {
            auto& state = *static_cast<Private*>(user);
            state.scrollback.emplace_back(cells, cells + cols);
            if (state.scrollback.size() > state.scrollbackLimit) {
                state.scrollback.pop_front();
            }
            return 1;
        },
        .sb_popline = [](int cols, VTermScreenCell* cells, void* user) -> int {
            auto& scrollback = static_cast<Private*>(user)->scrollback;
            if (scrollback.empty()) {
                return 0;
            }
            const Row& line = scrollback.back();
            const auto copied = std::min(line.size(), static_cast<std::size_t>(cols));
            std::copy_n(line.begin(), copied, cells);
            std::fill(cells + copied, cells + cols, blankCell());
            scrollback.pop_back();
            return 1;
        },
        .sb_clear = [](void* user) -> int {
            static_cast<Private*>(user)->scrollback.clear();
            return 1;
        },
    };

    d->vt = vterm_new(d->rows, d->cols);
    vterm_set_utf8(d->vt, 1);
    d->screen = vterm_obtain_screen(d->vt);
    vterm_screen_enable_altscreen(d->screen, 1);
    vterm_screen_enable_reflow(d->screen, true);
    vterm_screen_set_callbacks(d->screen, &callbacks, d.get());
    vterm_screen_reset(d->screen, 1);

    vterm_output_set_callback(d->vt, [](const char* s, size_t len, void* user) {
        static_cast<Private*>(user)->output.append(s, static_cast<qsizetype>(len));
    }, d.get());
}

TerminalScreen::~TerminalScreen()
{
    vterm_free(d->vt);
}

void TerminalScreen::feed(const QByteArray& bytes)
{
    vterm_input_write(d->vt, bytes.constData(), static_cast<std::size_t>(bytes.size()));
    d->scanModes(bytes);
}

void TerminalScreen::resize(QSize cells)
{
    d->rows = std::max(1, cells.height());
    d->cols = std::max(1, cells.width());
    vterm_set_size(d->vt, d->rows, d->cols);
}

QSize TerminalScreen::size() const
{
    return QSize(d->cols, d->rows);
}

QStringList TerminalScreen::lines() const
{
    QStringList result;
    for (int row = 0; row < d->rows; ++row) {
        result << rowText(screenRow(d->screen, row, d->cols));
    }
    return result;
}

QStringList TerminalScreen::scrollbackLines(int max) const
{
    const auto count = std::min(static_cast<std::size_t>(std::max(0, max)), d->scrollback.size());
    QStringList result;
    for (auto i = d->scrollback.size() - count; i < d->scrollback.size(); ++i) {
        result << rowText(d->scrollback[i]);
    }
    return result;
}

QPoint TerminalScreen::cursor() const
{
    VTermPos pos {};
    vterm_state_get_cursorpos(vterm_obtain_state(d->vt), &pos);
    return QPoint(pos.col, pos.row);
}

QString TerminalScreen::title() const
{
    return d->title;
}

bool TerminalScreen::altScreen() const
{
    return d->altScreen;
}

QByteArray TerminalScreen::redraw(int scrollbackMax) const
{
    QByteArray out;
    QByteArray sgr("0");

    out.append("\x1b[?1049h");
    if (!d->altScreen) {
        out.append("\x1b[?1049l");
    }
    out.append("\x1b[H\x1b[2J");

    if (!d->altScreen) {
        const auto count = std::min(static_cast<std::size_t>(std::max(0, scrollbackMax)), d->scrollback.size());
        for (auto i = d->scrollback.size() - count; i < d->scrollback.size(); ++i) {
            appendRow(out, sgr, d->scrollback[i], d->cols);
            out.append("\r\n");
        }
    }
    for (int row = 0; row < d->rows; ++row) {
        appendRow(out, sgr, screenRow(d->screen, row, d->cols), d->cols);
        if (row + 1 < d->rows) {
            out.append("\r\n");
        }
    }
    out.append("\x1b[0m");

    VTermPos pos {};
    vterm_state_get_cursorpos(vterm_obtain_state(d->vt), &pos);
    out.append("\x1b[")
        .append(QByteArray::number(pos.row + 1))
        .append(';')
        .append(QByteArray::number(pos.col + 1))
        .append('H');
    out.append(d->cursorVisible ? "\x1b[?25h" : "\x1b[?25l");

    if (d->appCursor) {
        out.append("\x1b[?1h");
    }
    if (d->bracketedPaste) {
        out.append("\x1b[?2004h");
    }
    switch (d->mouseMode) {
    case VTERM_PROP_MOUSE_CLICK:
        out.append("\x1b[?1000h");
        break;
    case VTERM_PROP_MOUSE_DRAG:
        out.append("\x1b[?1002h");
        break;
    case VTERM_PROP_MOUSE_MOVE:
        out.append("\x1b[?1003h");
        break;
    default:
        break;
    }
    if (d->sgrMouse) {
        out.append("\x1b[?1006h");
    }
    if (d->focusReport) {
        out.append("\x1b[?1004h");
    }
    return out;
}

QByteArray TerminalScreen::takeOutputToPty()
{
    return std::exchange(d->output, {});
}

}
