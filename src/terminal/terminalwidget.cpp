#include "terminal/terminalwidget.h"

#include "terminal/pty.h"
#include "perf/perflog.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QElapsedTimer>
#include <QEvent>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QFontMetricsF>
#include <QGraphicsOpacityEffect>
#include <QGuiApplication>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMetaMethod>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPropertyAnimation>
#include <QRegion>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QTimer>
#include <QUrl>
#include <QWheelEvent>

#include <vterm.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include "perf/perflog.h"

namespace belka::terminal {

namespace {

using Scrollback = std::deque<std::vector<VTermScreenCell>>;
using Range = std::pair<QPoint, QPoint>;
struct GlyphFit {
    qreal scale = 1;
    qreal inkCenter = 0;
};
using GlyphFits = std::unordered_map<std::uint64_t, GlyphFit>;

constexpr std::size_t kMaxScrollback = 5000;
constexpr int kWheelUnitsPerLine = 40;
constexpr int kFrameMs = 16;

const QColor kBackground {QStringLiteral("#1E2127")};
const QColor kDefaultForeground {QStringLiteral("#C8CCD4")};
const QColor kSelection {0x35, 0x74, 0xF0, 110};
const QColor kLink {QStringLiteral("#56A8F5")};

const QColor kAnsiPalette[16] {
    QColor(QStringLiteral("#1E2127")), QColor(QStringLiteral("#E06C75")),
    QColor(QStringLiteral("#98C379")), QColor(QStringLiteral("#D19A66")),
    QColor(QStringLiteral("#61AFEF")), QColor(QStringLiteral("#C678DD")),
    QColor(QStringLiteral("#56B6C2")), QColor(QStringLiteral("#ABB2BF")),
    QColor(QStringLiteral("#5C6370")), QColor(QStringLiteral("#E06C75")),
    QColor(QStringLiteral("#98C379")), QColor(QStringLiteral("#E5C07B")),
    QColor(QStringLiteral("#61AFEF")), QColor(QStringLiteral("#C678DD")),
    QColor(QStringLiteral("#56B6C2")), QColor(QStringLiteral("#FFFFFF")),
};

Qt::KeyboardModifier terminalCtrl()
{
#ifdef Q_OS_MACOS
    return Qt::MetaModifier;
#else
    return Qt::ControlModifier;
#endif
}

bool clipboardChord(int key, Qt::KeyboardModifiers mods, int letter)
{
    if (key != letter || !mods.testFlag(Qt::ControlModifier)) {
        return false;
    }
#ifdef Q_OS_MACOS
    return !mods.testFlag(Qt::ShiftModifier);
#else
    return mods.testFlag(Qt::ShiftModifier);
#endif
}

int modifiersOf(Qt::KeyboardModifiers mods)
{
    int mask = VTERM_MOD_NONE;
    if (mods & Qt::ShiftModifier) {
        mask |= VTERM_MOD_SHIFT;
    }
    if (mods & terminalCtrl()) {
        mask |= VTERM_MOD_CTRL;
    }
    if (mods & Qt::AltModifier) {
        mask |= VTERM_MOD_ALT;
    }
    return mask;
}

QColor toQColor(const VTermColor& color)
{
    return QColor(color.rgb.red, color.rgb.green, color.rgb.blue);
}

VTermColor toVTermColor(const QColor& color)
{
    VTermColor vcolor {};
    vterm_color_rgb(&vcolor, static_cast<uint8_t>(color.red()), static_cast<uint8_t>(color.green()),
                    static_cast<uint8_t>(color.blue()));
    return vcolor;
}

void appendCellText(QString& text, const VTermScreenCell& cell)
{
    if (cell.chars[0] == 0) {
        text += QLatin1Char(' ');
        return;
    }
    for (uint32_t codepoint : cell.chars) {
        if (codepoint == 0) {
            break;
        }
        text += QChar::fromUcs4(codepoint);
    }
}

QString cellText(const VTermScreenCell& cell)
{
    QString text;
    appendCellText(text, cell);
    return text;
}

VTermScreenCell blankCell()
{
    VTermScreenCell cell {};
    cell.width = 1;
    return cell;
}

bool isBlankCell(const VTermScreenCell& cell)
{
    const bool empty = cell.chars[0] == 0 || cell.chars[0] == U' ';
    return empty && VTERM_COLOR_IS_DEFAULT_BG(&cell.bg) && cell.attrs.underline == 0 && cell.attrs.reverse == 0
        && cell.attrs.strike == 0;
}

VTermScreenCell displayedCell(const Scrollback& scrollback, int offset, VTermScreen* screen, int row, int col)
{
    VTermScreenCell cell = blankCell();
    const int history = std::min(offset, static_cast<int>(scrollback.size()));
    if (row < history) {
        const auto index = scrollback.size() - static_cast<std::size_t>(history) + static_cast<std::size_t>(row);
        const auto& line = scrollback[index];
        if (col < static_cast<int>(line.size())) {
            cell = line[static_cast<std::size_t>(col)];
        }
    } else {
        vterm_screen_get_cell(screen, VTermPos {row - history, col}, &cell);
    }
    return cell;
}

bool isWordCell(const VTermScreenCell& cell)
{
    const QString text = cellText(cell);
    if (text.isEmpty()) {
        return false;
    }
    const QChar ch = text.at(0);
    return ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('-') || ch == QLatin1Char('.')
        || ch == QLatin1Char('/');
}

Range orderedRange(QPoint a, QPoint b)
{
    if (b.y() < a.y() || (b.y() == a.y() && b.x() < a.x())) {
        std::swap(a, b);
    }
    return {a, b};
}

bool inRange(const Range& range, int row, int col)
{
    const auto& [from, to] = range;
    if (row < from.y() || row > to.y()) {
        return false;
    }
    if (row == from.y() && col < from.x()) {
        return false;
    }
    return !(row == to.y() && col > to.x());
}

QPoint cellUnder(const QPointF& pos, int cellW, int cellH, int cols, int rows)
{
    const int col = std::clamp(static_cast<int>(pos.x()) / cellW, 0, cols - 1);
    const int row = std::clamp(static_cast<int>(pos.y()) / cellH, 0, rows - 1);
    return {col, row};
}

void setSelectionClipboard(const QString& text)
{
    QClipboard* clipboard = QGuiApplication::clipboard();
    if (clipboard->supportsSelection()) {
        clipboard->setText(text, QClipboard::Selection);
    }
}

void copyToClipboard(const QString& text)
{
    QGuiApplication::clipboard()->setText(text);
    setSelectionClipboard(text);
}

constexpr int kCopyToastVisibleMs = 1500;
constexpr int kCopyToastFadeMs = 200;
constexpr int kCopyToastMargin = 12;

class CopyToast : public QLabel {
public:
    explicit CopyToast(QWidget* parent) : QLabel(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
        setFont(QGuiApplication::font());
        setStyleSheet(QStringLiteral("background: #3574F0; color: #FFFFFF; font-weight: bold; border-radius: 6px; padding: 8px 14px;"));

        opacity = new QGraphicsOpacityEffect(this);
        setGraphicsEffect(opacity);
        fade = new QPropertyAnimation(opacity, "opacity", this);
        fade->setDuration(kCopyToastFadeMs);
        fade->setStartValue(1.0);
        fade->setEndValue(0.0);
        connect(fade, &QPropertyAnimation::finished, this, &QWidget::hide);

        hideTimer.setSingleShot(true);
        connect(&hideTimer, &QTimer::timeout, this, [this] { fade->start(); });

        hide();
    }

    void showCopied(int lines)
    {
        fade->stop();
        opacity->setOpacity(1.0);
        setText(lines > 1 ? QStringLiteral("Texto copiado no clipboard (%1 linhas)").arg(lines) : QStringLiteral("Texto copiado no clipboard"));
        adjustSize();
        placeInCorner();
        show();
        raise();
        hideTimer.start(kCopyToastVisibleMs);
    }

    void placeInCorner()
    {
        const QWidget* host = parentWidget();
        move(host->width() - width() - kCopyToastMargin, host->height() - height() - kCopyToastMargin);
    }

private:
    QGraphicsOpacityEffect* opacity = nullptr;
    QPropertyAnimation* fade = nullptr;
    QTimer hideTimer;
};

struct TextUrl {
    int start = 0;
    int end = 0;
    QUrl url;
};

struct LinkSpan {
    int row = -1;
    int startCol = 0;
    int endCol = 0;
    QUrl url;
};

QString trimUrlTail(QString url)
{
    while (!url.isEmpty()) {
        const QChar last = url.back();
        if (last == QLatin1Char('.') || last == QLatin1Char(',') || last == QLatin1Char(';')
            || last == QLatin1Char(':')) {
            url.chop(1);
        } else if (last == QLatin1Char(')') && url.count(QLatin1Char('(')) < url.count(last)) {
            url.chop(1);
        } else if (last == QLatin1Char(']') && url.count(QLatin1Char('[')) < url.count(last)) {
            url.chop(1);
        } else {
            break;
        }
    }
    return url;
}

QList<TextUrl> findUrls(const QString& text)
{
    static const QRegularExpression pattern(QStringLiteral(R"re((?:https?|file)://[^\s"'<>]+)re"));
    QList<TextUrl> found;
    QRegularExpressionMatchIterator it = pattern.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        const QString trimmed = trimUrlTail(match.captured(0));
        const QUrl url(trimmed);
        if (!url.isValid() || (url.host().isEmpty() && url.path().isEmpty())) {
            continue;
        }
        const int start = static_cast<int>(match.capturedStart(0));
        found.append({start, start + static_cast<int>(trimmed.size()), url});
    }
    return found;
}

std::optional<LinkSpan> linkAt(const Scrollback& scrollback, int offset, VTermScreen* screen, int cols, int row,
                               int col)
{
    QString text;
    QList<int> columns;
    for (int c = 0; c < cols; ++c) {
        const VTermScreenCell cell = displayedCell(scrollback, offset, screen, row, c);
        if (cell.width == 0) {
            continue;
        }
        const QString chars = cellText(cell);
        text += chars;
        for (qsizetype i = 0; i < chars.size(); ++i) {
            columns.append(c);
        }
    }
    for (const TextUrl& found : findUrls(text)) {
        const int first = columns.at(found.start);
        const int last = columns.at(found.end - 1);
        if (col >= first && col <= last) {
            return LinkSpan {row, first, last + 1, found.url};
        }
    }
    return std::nullopt;
}

void sendPaste(VTerm* vt, const QString& text)
{
    vterm_keyboard_start_paste(vt);
    for (const auto codepoint : text.toUcs4()) {
        vterm_keyboard_unichar(vt, static_cast<uint32_t>(codepoint), VTERM_MOD_NONE);
    }
    vterm_keyboard_end_paste(vt);
}

QRect cellsRect(const VTermRect& rect, int cellW, int cellH)
{
    return QRect(rect.start_col * cellW, rect.start_row * cellH, (rect.end_col - rect.start_col) * cellW,
                 (rect.end_row - rect.start_row) * cellH);
}

QRect posRect(const VTermPos& pos, int cellW, int cellH)
{
    return QRect(pos.col * cellW, pos.row * cellH, cellW, cellH);
}

struct CellStyle {
    QColor fg;
    QColor bg;
    bool paintBg = false;
    bool selected = false;
    bool bold = false;
    bool italic = false;
    bool underline = false;

    bool operator==(const CellStyle&) const = default;
};

struct PaintContext {
    QPainter& painter;
    const Scrollback& scrollback;
    VTermScreen* screen;
    const QFont (&fonts)[2][2];
    int scrollOffset;
    int cellW;
    int cellH;
    int ascent;
    Range selection;
    bool hasSelection;
    const QFont* currentFont = nullptr;
    LinkSpan hover;
    GlyphFits& fits;
};

CellStyle styleOf(const PaintContext& ctx, const VTermScreenCell& cell, int row, int col)
{
    VTermColor fg = cell.fg;
    VTermColor bg = cell.bg;
    vterm_screen_convert_color_to_rgb(ctx.screen, &fg);
    vterm_screen_convert_color_to_rgb(ctx.screen, &bg);

    CellStyle style;
    style.fg = VTERM_COLOR_IS_DEFAULT_FG(&cell.fg) ? kDefaultForeground : toQColor(fg);
    style.bg = VTERM_COLOR_IS_DEFAULT_BG(&cell.bg) ? kBackground : toQColor(bg);
    style.paintBg = !VTERM_COLOR_IS_DEFAULT_BG(&cell.bg);
    if (cell.attrs.reverse != 0) {
        std::swap(style.fg, style.bg);
        style.paintBg = true;
    }
    style.selected = ctx.hasSelection && inRange(ctx.selection, row, col);
    style.bold = cell.attrs.bold != 0;
    style.italic = cell.attrs.italic != 0;
    style.underline = cell.attrs.underline != 0;
    if (row == ctx.hover.row && col >= ctx.hover.startCol && col < ctx.hover.endCol) {
        style.fg = kLink;
        style.underline = true;
    }
    return style;
}

GlyphFit fitGlyph(PaintContext& ctx, const QFont& font, const QString& text, std::uint64_t key, bool cacheable,
                  qreal width)
{
    if (cacheable) {
        if (const auto found = ctx.fits.find(key); found != ctx.fits.end()) {
            return found->second;
        }
    }
    const QRectF ink = QFontMetricsF(font).tightBoundingRect(text);
    GlyphFit fit;
    if (ink.width() > width) {
        fit.scale = width / ink.width();
    }
    fit.inkCenter = ink.center().x();
    if (cacheable) {
        ctx.fits.emplace(key, fit);
    }
    return fit;
}

struct BoxArms {
    std::uint8_t left = 0;
    std::uint8_t right = 0;
    std::uint8_t up = 0;
    std::uint8_t down = 0;
};

struct BoxSpec {
    std::uint32_t codepoint;
    BoxArms arms;
};

struct DashSpec {
    std::uint32_t codepoint;
    bool horizontal;
    int count;
    bool heavy;
};

constexpr BoxSpec kBoxSpecs[] {
    {0x2500, {1, 1, 0, 0}}, {0x2501, {2, 2, 0, 0}}, {0x2502, {0, 0, 1, 1}}, {0x2503, {0, 0, 2, 2}},
    {0x250C, {0, 1, 0, 1}}, {0x250F, {0, 2, 0, 2}}, {0x2510, {1, 0, 0, 1}}, {0x2513, {2, 0, 0, 2}},
    {0x2514, {0, 1, 1, 0}}, {0x2517, {0, 2, 2, 0}}, {0x2518, {1, 0, 1, 0}}, {0x251B, {2, 0, 2, 0}},
    {0x251C, {0, 1, 1, 1}}, {0x2523, {0, 2, 2, 2}}, {0x2524, {1, 0, 1, 1}}, {0x252B, {2, 0, 2, 2}},
    {0x252C, {1, 1, 0, 1}}, {0x2533, {2, 2, 0, 2}}, {0x2534, {1, 1, 1, 0}}, {0x253B, {2, 2, 2, 0}},
    {0x253C, {1, 1, 1, 1}}, {0x254B, {2, 2, 2, 2}},
    {0x2550, {3, 3, 0, 0}}, {0x2551, {0, 0, 3, 3}}, {0x2554, {0, 3, 0, 3}}, {0x2557, {3, 0, 0, 3}},
    {0x255A, {0, 3, 3, 0}}, {0x255D, {3, 0, 3, 0}}, {0x2560, {0, 3, 3, 3}}, {0x2563, {3, 0, 3, 3}},
    {0x2566, {3, 3, 0, 3}}, {0x2569, {3, 3, 3, 0}}, {0x256C, {3, 3, 3, 3}},
};

constexpr DashSpec kDashSpecs[] {
    {0x2504, true, 3, false}, {0x2505, true, 3, true}, {0x2506, false, 3, false}, {0x2507, false, 3, true},
    {0x2508, true, 4, false}, {0x2509, true, 4, true}, {0x250A, false, 4, false}, {0x250B, false, 4, true},
    {0x254C, true, 2, false}, {0x254D, true, 2, true}, {0x254E, false, 2, false}, {0x254F, false, 2, true},
};

template <typename Table, typename Pred>
const auto* findSpec(const Table& table, Pred matches)
{
    const auto found = std::find_if(std::begin(table), std::end(table), matches);
    return found == std::end(table) ? nullptr : &*found;
}

bool paintBlockGlyph(QPainter& painter, const QRect& r, std::uint32_t codepoint, const QColor& color)
{
    const int x = r.left();
    const int y = r.top();
    const int w = r.width();
    const int h = r.height();
    const auto fill = [&painter, &color](int fx, int fy, int fw, int fh) {
        painter.fillRect(QRect(fx, fy, fw, fh), color);
    };

    if (codepoint == 0x2588) {
        fill(x, y, w, h);
    } else if (codepoint == 0x2580) {
        fill(x, y, w, h / 2);
    } else if (codepoint == 0x2594) {
        fill(x, y, w, std::max(1, h / 8));
    } else if (codepoint >= 0x2581 && codepoint <= 0x2587) {
        const int blockH = (h * static_cast<int>(codepoint - 0x2580) + 7) / 8;
        fill(x, y + h - blockH, w, blockH);
    } else if (codepoint >= 0x2589 && codepoint <= 0x258F) {
        const int blockW = (w * static_cast<int>(0x2590 - codepoint) + 7) / 8;
        fill(x, y, blockW, h);
    } else if (codepoint == 0x2590) {
        fill(x + w / 2, y, w - w / 2, h);
    } else if (codepoint == 0x2595) {
        const int blockW = std::max(1, w / 8);
        fill(x + w - blockW, y, blockW, h);
    } else if (codepoint >= 0x2591 && codepoint <= 0x2593) {
        QColor shade = color;
        shade.setAlpha(codepoint == 0x2591 ? 64 : codepoint == 0x2592 ? 128 : 192);
        painter.fillRect(r, shade);
    } else {
        return false;
    }
    return true;
}

void paintArms(QPainter& painter, const QRect& r, const BoxArms& arms, int t, const QColor& color)
{
    const int left = r.left();
    const int top = r.top();
    const int right = r.left() + r.width();
    const int bottom = r.top() + r.height();
    const int cx = left + r.width() / 2;
    const int cy = top + r.height() / 2;
    const auto fill = [&painter, &color](int fx, int fy, int fw, int fh) {
        if (fw > 0 && fh > 0) {
            painter.fillRect(QRect(fx, fy, fw, fh), color);
        }
    };
    const auto thickness = [t](std::uint8_t weight) { return weight == 2 ? 2 * t : t; };

    if (arms.left == 3 || arms.right == 3 || arms.up == 3 || arms.down == 3) {
        if (arms.right) {
            const int topX = arms.up ? cx + t : arms.down ? cx - 2 * t : cx;
            const int bottomX = arms.down ? cx + t : arms.up ? cx - 2 * t : cx;
            fill(topX, cy - 2 * t, right - topX, t);
            fill(bottomX, cy + t, right - bottomX, t);
        }
        if (arms.left) {
            const int topX = arms.up ? cx - t : arms.down ? cx + 2 * t : cx;
            const int bottomX = arms.down ? cx - t : arms.up ? cx + 2 * t : cx;
            fill(left, cy - 2 * t, topX - left, t);
            fill(left, cy + t, bottomX - left, t);
        }
        if (arms.down) {
            const int leftY = arms.left ? cy + t : arms.right ? cy - 2 * t : cy;
            const int rightY = arms.right ? cy + t : arms.left ? cy - 2 * t : cy;
            fill(cx - 2 * t, leftY, t, bottom - leftY);
            fill(cx + t, rightY, t, bottom - rightY);
        }
        if (arms.up) {
            const int leftY = arms.left ? cy - t : arms.right ? cy + 2 * t : cy;
            const int rightY = arms.right ? cy - t : arms.left ? cy + 2 * t : cy;
            fill(cx - 2 * t, top, t, leftY - top);
            fill(cx + t, top, t, rightY - top);
        }
        return;
    }

    if (arms.right) {
        const int th = thickness(arms.right);
        fill(cx - th / 2, cy - th / 2, right - (cx - th / 2), th);
    }
    if (arms.left) {
        const int th = thickness(arms.left);
        fill(left, cy - th / 2, (cx + th / 2) - left, th);
    }
    if (arms.down) {
        const int tv = thickness(arms.down);
        fill(cx - tv / 2, cy - tv / 2, tv, bottom - (cy - tv / 2));
    }
    if (arms.up) {
        const int tv = thickness(arms.up);
        fill(cx - tv / 2, top, tv, (cy + tv / 2) - top);
    }
}

void paintDashes(QPainter& painter, const QRect& r, const DashSpec& spec, int t, const QColor& color)
{
    const int thick = spec.heavy ? 2 * t : t;
    const int length = spec.horizontal ? r.width() : r.height();
    for (int k = 0; k < spec.count; ++k) {
        const int from = k * length / spec.count;
        const int to = (k + 1) * length / spec.count;
        const int gap = std::max(1, (to - from) / 4);
        const int seg = to - from - gap;
        if (spec.horizontal) {
            const int cy = r.top() + r.height() / 2;
            painter.fillRect(QRect(r.left() + from, cy - thick / 2, seg, thick), color);
        } else {
            const int cx = r.left() + r.width() / 2;
            painter.fillRect(QRect(cx - thick / 2, r.top() + from, thick, seg), color);
        }
    }
}

void paintRoundedCorner(QPainter& painter, const QRect& r, std::uint32_t codepoint, int t, const QColor& color)
{
    const bool toRight = codepoint == 0x256D || codepoint == 0x2570;
    const bool toDown = codepoint == 0x256D || codepoint == 0x256E;
    const qreal cx = r.left() + r.width() / 2 - t / 2 + t / 2.0;
    const qreal cy = r.top() + r.height() / 2 - t / 2 + t / 2.0;
    const QPointF start(toRight ? r.left() + r.width() : r.left(), cy);
    const QPointF end(cx, toDown ? r.top() + r.height() : r.top());
    QPainterPath path(start);
    path.quadTo(QPointF(cx, cy), end);

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(color, t, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(path);
    painter.restore();
}

bool paintLineGlyph(QPainter& painter, const QRect& r, std::uint32_t codepoint, const QColor& color)
{
    if (codepoint >= 0x2580 && codepoint <= 0x259F) {
        return paintBlockGlyph(painter, r, codepoint, color);
    }
    if (codepoint < 0x2500 || codepoint > 0x257F) {
        return false;
    }
    const int t = std::max(1, static_cast<int>(std::lround(r.height() / 16.0)));
    if (const auto* dash = findSpec(kDashSpecs, [codepoint](const DashSpec& spec) { return spec.codepoint == codepoint; })) {
        paintDashes(painter, r, *dash, t, color);
        return true;
    }
    if (codepoint >= 0x256D && codepoint <= 0x2570) {
        paintRoundedCorner(painter, r, codepoint, t, color);
        return true;
    }
    const auto* box = findSpec(kBoxSpecs, [codepoint](const BoxSpec& spec) { return spec.codepoint == codepoint; });
    if (!box) {
        return false;
    }
    paintArms(painter, r, box->arms, t, color);
    return true;
}

void paintCell(PaintContext& ctx, int row, int col, int span, const VTermScreenCell& cell, const CellStyle& style)
{
    const QRect rect(col * ctx.cellW, row * ctx.cellH, span * ctx.cellW, ctx.cellH);
    ctx.painter.setClipRect(rect, Qt::ReplaceClip);
    if (style.paintBg) {
        ctx.painter.fillRect(rect, style.bg);
    }
    if (style.selected) {
        ctx.painter.fillRect(rect, kSelection);
    }
    const bool drawn = cell.chars[1] == 0 && span == 1 && paintLineGlyph(ctx.painter, rect, cell.chars[0], style.fg);
    if (!drawn && cell.chars[0] != 0 && cell.chars[0] != U' ') {
        const int variant = (style.bold ? 2 : 0) | (style.italic ? 1 : 0);
        const QFont& font = ctx.fonts[variant >> 1][variant & 1];
        if (ctx.currentFont != &font) {
            ctx.painter.setFont(font);
            ctx.currentFont = &font;
        }
        ctx.painter.setPen(style.fg);
        const QString text = cellText(cell);
        const auto key = (static_cast<std::uint64_t>(cell.chars[0]) << 3) | (static_cast<std::uint64_t>(variant) << 1)
            | (span == 2 ? 1u : 0u);
        const GlyphFit fit = fitGlyph(ctx, font, text, key, cell.chars[1] == 0, span * ctx.cellW);
        if (fit.scale < 1) {
            ctx.painter.save();
            ctx.painter.translate(rect.left() + rect.width() / 2.0, rect.top() + ctx.ascent);
            ctx.painter.scale(fit.scale, 1);
            ctx.painter.drawText(QPointF(-fit.inkCenter, 0), text);
            ctx.painter.restore();
        } else {
            ctx.painter.drawText(QPoint(rect.left(), rect.top() + ctx.ascent), text);
        }
    }
    if (style.underline) {
        ctx.painter.setClipping(false);
        ctx.painter.fillRect(QRect(rect.left(), rect.bottom(), rect.width(), 1), style.fg);
        ctx.painter.setClipping(true);
    }
}

void paintRow(PaintContext& ctx, int row, int firstCol, int lastCol)
{
    const auto cellAt = [&ctx, row](int col) {
        return displayedCell(ctx.scrollback, ctx.scrollOffset, ctx.screen, row, col);
    };

    int col = firstCol;
    while (col > 0 && cellAt(col).width == 0) {
        --col;
    }

    while (col <= lastCol) {
        const VTermScreenCell cell = cellAt(col);
        if (cell.width == 0) {
            ++col;
            continue;
        }
        const int span = cell.width == 2 ? 2 : 1;
        paintCell(ctx, row, col, span, cell, styleOf(ctx, cell, row, col));
        col += span;
    }
}

}

struct TerminalWidget::Private {
    VTerm* vt = nullptr;
    VTermScreen* screen = nullptr;
    Pty* pty = nullptr;
    QFont font;
    QFont variants[2][2];
    int cellW = 1;
    int cellH = 1;
    VTermPos cursor {};
    bool cursorVisible = true;
    QString titleBuffer;
    int rows = 24;
    int cols = 80;
    Scrollback scrollback;
    int scrollOffset = 0;
    int wheelAccumulator = 0;
    QPoint anchor;
    QPoint focus;
    bool selecting = false;
    bool hasSelection = false;
    LinkSpan hover;
    int mouseMode = VTERM_PROP_MOUSE_NONE;
    bool altScreen = false;
    QWidget* widget = nullptr;
    QByteArray pending;
    QRegion dirty;
    QElapsedTimer sinceFrame;
    QElapsedTimer openTimer;
    bool openBytesPending = false;
    bool openPaintPending = false;
    bool fullDirty = false;
    bool processScheduled = false;
    bool framePending = false;
    bool echoPending = false;
    GlyphFits glyphFits;
    CopyToast* toast = nullptr;

    void queue(const QByteArray& bytes)
    {
        pending.append(bytes);
        if (!processScheduled) {
            processScheduled = true;
            QTimer::singleShot(0, widget, [this] {
                processScheduled = false;
                processPending();
                requestPaint();
            });
        }
    }

    void processPending()
    {
        if (pending.isEmpty()) {
            return;
        }
        vterm_input_write(vt, pending.constData(), static_cast<size_t>(pending.size()));
        pending.clear();
        vterm_screen_flush_damage(screen);
    }

    void invalidate(const QRect& rect)
    {
        if (scrollOffset > 0) {
            fullDirty = true;
        } else {
            dirty += rect;
        }
    }

    void requestPaint()
    {
        if (echoPending || sinceFrame.hasExpired(kFrameMs)) {
            echoPending = false;
            flushDirty();
        } else if (!framePending) {
            framePending = true;
            const auto wait = std::max<qint64>(0, kFrameMs - sinceFrame.elapsed());
            QTimer::singleShot(static_cast<int>(wait), widget, [this] {
                framePending = false;
                flushDirty();
            });
        }
    }

    void flushDirty()
    {
        if (fullDirty) {
            widget->update();
        } else if (!dirty.isEmpty()) {
            QRegion padded;
            for (const QRect& rect : dirty) {
                padded += rect.adjusted(-1, -1, 1, 1);
            }
            widget->update(padded);
        }
        fullDirty = false;
        dirty = QRegion();
        sinceFrame.restart();
    }

    void scrollBy(int lines)
    {
        scrollOffset = std::clamp(scrollOffset + lines, 0, static_cast<int>(scrollback.size()));
    }

    void wheelToProgram(int lines, QPoint cell, int mods)
    {
        const VTermModifier modifier = static_cast<VTermModifier>(mods);
        const int button = lines > 0 ? 4 : 5;
        vterm_mouse_move(vt, cell.y(), cell.x(), modifier);
        for (int n = lines > 0 ? lines : -lines; n > 0; --n) {
            vterm_mouse_button(vt, button, true, modifier);
        }
        scrollOffset = 0;
    }

    void arrowsToProgram(int lines)
    {
        const VTermKey key = lines > 0 ? VTERM_KEY_UP : VTERM_KEY_DOWN;
        for (int n = lines > 0 ? lines : -lines; n > 0; --n) {
            vterm_keyboard_key(vt, key, VTERM_MOD_NONE);
        }
        scrollOffset = 0;
    }

    void setCellFont(const QFont& newFont)
    {
        font = newFont;
        glyphFits.clear();
        for (int bold = 0; bold < 2; ++bold) {
            for (int italic = 0; italic < 2; ++italic) {
                variants[bold][italic] = font;
                variants[bold][italic].setBold(bold != 0);
                variants[bold][italic].setItalic(italic != 0);
            }
        }
        const QFontMetrics metrics(font);
        cellW = metrics.horizontalAdvance(QLatin1Char('M'));
        cellH = metrics.height();
    }

    bool fitGrid(int widthPx, int heightPx)
    {
        const int gridCols = std::max(1, widthPx / cellW);
        const int gridRows = std::max(1, heightPx / cellH);
        scrollOffset = std::min(scrollOffset, static_cast<int>(scrollback.size()));
        if (gridCols == cols && gridRows == rows) {
            return false;
        }
        cols = gridCols;
        rows = gridRows;
        vterm_set_size(vt, rows, cols);
        if (pty) {
            pty->resize(QSize(cols, rows));
        }
        return true;
    }
};

TerminalWidget::TerminalWidget(QWidget* parent) : QWidget(parent), d(std::make_unique<Private>())
{
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_InputMethodEnabled);
    setMouseTracking(true);

    QFont font(QStringLiteral("JetBrains Mono"), 10);
    if (!QFontDatabase::families().contains(font.family())) {
        font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        font.setPointSize(10);
    }
    d->setCellFont(font);
    d->toast = new CopyToast(this);

    static const VTermScreenCallbacks callbacks {
        .damage = [](VTermRect rect, void* user) -> int {
            auto* widget = static_cast<TerminalWidget*>(user);
            widget->d->invalidate(cellsRect(rect, widget->d->cellW, widget->d->cellH));
            return 1;
        },
        .moverect = [](VTermRect dest, VTermRect src, void* user) -> int {
            auto* widget = static_cast<TerminalWidget*>(user);
            const int cellW = widget->d->cellW;
            const int cellH = widget->d->cellH;
            widget->d->invalidate(cellsRect(dest, cellW, cellH) | cellsRect(src, cellW, cellH));
            return 1;
        },
        .movecursor = [](VTermPos pos, VTermPos oldPos, int, void* user) -> int {
            auto* widget = static_cast<TerminalWidget*>(user);
            const int cellW = widget->d->cellW;
            const int cellH = widget->d->cellH;
            widget->d->cursor = pos;
            widget->d->invalidate(posRect(oldPos, cellW, cellH) | posRect(pos, cellW, cellH));
            return 1;
        },
        .settermprop = [](VTermProp prop, VTermValue* val, void* user) -> int {
            if (prop == VTERM_PROP_TITLE) {
                auto* widget = static_cast<TerminalWidget*>(user);
                const VTermStringFragment& fragment = val->string;
                if (fragment.initial) {
                    widget->d->titleBuffer.clear();
                }
                widget->d->titleBuffer += QString::fromUtf8(fragment.str, static_cast<qsizetype>(fragment.len));
                if (fragment.final) {
                    emit widget->titleChanged(widget->d->titleBuffer);
                }
            } else if (prop == VTERM_PROP_CURSORVISIBLE) {
                auto* widget = static_cast<TerminalWidget*>(user);
                widget->d->cursorVisible = val->boolean;
                widget->d->invalidate(posRect(widget->d->cursor, widget->d->cellW, widget->d->cellH));
            } else if (prop == VTERM_PROP_MOUSE) {
                static_cast<TerminalWidget*>(user)->d->mouseMode = val->number;
            } else if (prop == VTERM_PROP_ALTSCREEN) {
                static_cast<TerminalWidget*>(user)->d->altScreen = val->boolean;
            }
            return 1;
        },
        .bell = nullptr,
        .resize = nullptr,
        .sb_pushline = [](int cols, const VTermScreenCell* cells, void* user) -> int {
            auto* widget = static_cast<TerminalWidget*>(user);
            auto& scrollback = widget->d->scrollback;
            std::vector<VTermScreenCell> line;
            if (scrollback.size() >= kMaxScrollback) {
                line = std::move(scrollback.front());
                scrollback.pop_front();
            }
            int kept = cols;
            while (kept > 0 && isBlankCell(cells[kept - 1])) {
                --kept;
            }
            line.assign(cells, cells + kept);
            scrollback.push_back(std::move(line));
            if (widget->d->scrollOffset > 0) {
                widget->d->scrollOffset = std::min(widget->d->scrollOffset + 1, static_cast<int>(scrollback.size()));
            }
            return 1;
        },
        .sb_popline = [](int cols, VTermScreenCell* cells, void* user) -> int {
            auto& scrollback = static_cast<TerminalWidget*>(user)->d->scrollback;
            if (scrollback.empty()) {
                return 0;
            }
            const auto& line = scrollback.back();
            const auto copied = std::min(line.size(), static_cast<std::size_t>(cols));
            std::copy_n(line.begin(), copied, cells);
            std::fill(cells + copied, cells + cols, blankCell());
            scrollback.pop_back();
            return 1;
        },
        .sb_clear = [](void* user) -> int {
            auto* widget = static_cast<TerminalWidget*>(user);
            widget->d->scrollback.clear();
            widget->d->scrollOffset = 0;
            return 1;
        },
    };

    d->widget = this;
    d->sinceFrame.start();
    d->vt = vterm_new(d->rows, d->cols);
    vterm_set_utf8(d->vt, 1);
    d->screen = vterm_obtain_screen(d->vt);
    vterm_screen_set_callbacks(d->screen, &callbacks, this);
    vterm_screen_enable_altscreen(d->screen, 1);
    vterm_screen_reset(d->screen, 1);

    VTermState* state = vterm_obtain_state(d->vt);
    for (int index = 0; index < 16; ++index) {
        VTermColor color = toVTermColor(kAnsiPalette[index]);
        vterm_state_set_palette_color(state, index, &color);
    }
    VTermColor defaultFg = toVTermColor(kDefaultForeground);
    VTermColor defaultBg = toVTermColor(kBackground);
    vterm_state_set_default_colors(state, &defaultFg, &defaultBg);

    vterm_output_set_callback(d->vt, [](const char* s, size_t len, void* user) {
        auto* widget = static_cast<TerminalWidget*>(user);
        if (widget->d->pty && widget->d->pty->isRunning()) {
            widget->d->pty->write(QByteArray(s, static_cast<qsizetype>(len)));
        }
    }, this);
}

TerminalWidget::~TerminalWidget()
{
    delete d->pty;
    d->pty = nullptr;
    vterm_free(d->vt);
}

bool TerminalWidget::start(const QString& program, const QStringList& arguments, const QString& workingDirectory)
{
    delete d->pty;
    d->pty = new Pty(this);
    connect(d->pty, &Pty::dataReceived, this, [this](const QByteArray& bytes) {
        if (d->openBytesPending) {
            d->openBytesPending = false;
            d->openPaintPending = true;
            perf::logElapsed(QStringLiteral("terminal.open.firstbytes"), d->openTimer);
        }
        d->queue(bytes);
    });
    connect(d->pty, &Pty::finished, this, &TerminalWidget::finished);
    d->openTimer.start();
    d->openBytesPending = true;
    d->openPaintPending = false;
    return d->pty->start(program, arguments, workingDirectory, QSize(d->cols, d->rows));
}

void TerminalWidget::terminate()
{
    if (d->pty) {
        d->pty->terminate();
    }
}

QSize TerminalWidget::gridSize() const { return QSize(d->cols, d->rows); }

QString TerminalWidget::screenText() const
{
    QStringList lines;
    for (int row = 0; row < d->rows; ++row) {
        QString line;
        for (int col = 0; col < d->cols;) {
            VTermScreenCell cell {};
            vterm_screen_get_cell(d->screen, VTermPos {row, col}, &cell);
            line += cellText(cell);
            col += cell.width == 2 ? 2 : 1;
        }
        while (line.endsWith(QLatin1Char(' '))) {
            line.chop(1);
        }
        lines << line;
    }
    while (!lines.isEmpty() && lines.last().isEmpty()) {
        lines.removeLast();
    }
    return lines.join(QLatin1Char('\n'));
}

QString TerminalWidget::selectedText() const
{
    if (!d->hasSelection) {
        return {};
    }
    const auto [from, to] = orderedRange(d->anchor, d->focus);
    QStringList lines;
    for (int row = from.y(); row <= to.y(); ++row) {
        const int firstCol = row == from.y() ? from.x() : 0;
        const int lastCol = row == to.y() ? to.x() : d->cols - 1;
        QString line;
        for (int col = firstCol; col <= lastCol; ++col) {
            const VTermScreenCell cell = displayedCell(d->scrollback, d->scrollOffset, d->screen, row, col);
            if (cell.width != 0) {
                line += cellText(cell);
            }
        }
        while (line.endsWith(QLatin1Char(' '))) {
            line.chop(1);
        }
        lines << line;
    }
    return lines.join(QLatin1Char('\n'));
}

void TerminalWidget::copySelection()
{
    const QString text = selectedText();
    if (text.isEmpty()) {
        return;
    }
    copyToClipboard(text);
    const int lines = static_cast<int>(text.count(QLatin1Char('\n'))) + 1;
    d->toast->showCopied(lines);
    emit copied(static_cast<int>(text.size()), lines);
}

int TerminalWidget::scrollbackLines() const { return static_cast<int>(d->scrollback.size()); }

int TerminalWidget::scrollOffset() const { return d->scrollOffset; }

void TerminalWidget::feed(const QByteArray& bytes)
{
    d->pending.append(bytes);
    d->processPending();
    d->flushDirty();
}

void TerminalWidget::paintEvent(QPaintEvent* event)
{
    static perf::Rate paintRate(QStringLiteral("terminal.paint"));
    const perf::RateSpan paintSpan(paintRate);
    if (d->openPaintPending) {
        d->openPaintPending = false;
        perf::logElapsed(QStringLiteral("terminal.open.firstpaint"), d->openTimer);
    }
    QPainter painter(this);
    painter.setRenderHint(QPainter::TextAntialiasing);
    const QRect dirty = event->rect();
    painter.fillRect(dirty, kBackground);

    const int firstRow = std::max(0, dirty.top() / d->cellH);
    const int lastRow = std::min(d->rows - 1, dirty.bottom() / d->cellH);
    const int firstCol = std::max(0, dirty.left() / d->cellW);
    const int lastCol = std::min(d->cols - 1, dirty.right() / d->cellW);

    PaintContext ctx {painter,
                      d->scrollback,
                      d->screen,
                      d->variants,
                      d->scrollOffset,
                      d->cellW,
                      d->cellH,
                      QFontMetrics(d->font).ascent(),
                      orderedRange(d->anchor, d->focus),
                      d->hasSelection,
                      nullptr,
                      d->hover,
                      d->glyphFits};
    for (int row = firstRow; row <= lastRow; ++row) {
        paintRow(ctx, row, firstCol, lastCol);
    }
    painter.setClipRect(dirty);

    const bool cursorOnScreen = d->cursor.row < d->rows && d->cursor.col < d->cols;
    if (d->scrollOffset == 0 && d->cursorVisible && cursorOnScreen) {
        const QRect cursorRect(d->cursor.col * d->cellW, d->cursor.row * d->cellH, d->cellW, d->cellH);
        if (hasFocus()) {
            QColor fill = kDefaultForeground;
            fill.setAlpha(160);
            painter.fillRect(cursorRect, fill);
        } else {
            painter.setPen(kDefaultForeground);
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(cursorRect.adjusted(0, 0, -1, -1));
        }
    }
}

void TerminalWidget::inputMethodEvent(QInputMethodEvent* event)
{
    const QString commit = event->commitString();
    if (!commit.isEmpty()) {
        typeText(commit);
    }
    event->accept();
}

void TerminalWidget::typeText(const QString& text)
{
    d->scrollOffset = 0;
    d->echoPending = true;
    for (const auto codepoint : text.toUcs4()) {
        vterm_keyboard_unichar(d->vt, static_cast<uint32_t>(codepoint), VTERM_MOD_NONE);
    }
    update();
}

void TerminalWidget::pressEnter()
{
    d->scrollOffset = 0;
    d->echoPending = true;
    vterm_keyboard_key(d->vt, VTERM_KEY_ENTER, VTERM_MOD_NONE);
    update();
}

void TerminalWidget::pressDown()
{
    d->scrollOffset = 0;
    vterm_keyboard_key(d->vt, VTERM_KEY_DOWN, VTERM_MOD_NONE);
    update();
}

QVariant TerminalWidget::inputMethodQuery(Qt::InputMethodQuery query) const
{
    switch (query) {
    case Qt::ImEnabled:
        return true;
    case Qt::ImCursorRectangle:
        return QRectF(d->cursor.col * d->cellW, d->cursor.row * d->cellH, d->cellW, d->cellH);
    default:
        return QWidget::inputMethodQuery(query);
    }
}

void TerminalWidget::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    d->toast->placeInCorner();
    if (d->fitGrid(width(), height())) {
        update();
    }
}

void TerminalWidget::focusInEvent(QFocusEvent* event)
{
    QWidget::focusInEvent(event);
    vterm_state_focus_in(vterm_obtain_state(d->vt));
}

void TerminalWidget::focusOutEvent(QFocusEvent* event)
{
    QWidget::focusOutEvent(event);
    vterm_state_focus_out(vterm_obtain_state(d->vt));
}

void TerminalWidget::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::FontChange) {
        d->setCellFont(font());
        d->fitGrid(width(), height());
        update();
    }
    QWidget::changeEvent(event);
}

void TerminalWidget::keyPressEvent(QKeyEvent* event)
{
    const int key = event->key();
    const Qt::KeyboardModifiers modifiers = event->modifiers();
    d->echoPending = true;
    if (clipboardChord(key, modifiers, Qt::Key_C)) {
        if (d->hasSelection) {
            copySelection();
        }
        event->accept();
        return;
    }
    if (clipboardChord(key, modifiers, Qt::Key_V) || ((modifiers & Qt::ShiftModifier) && key == Qt::Key_Insert)) {
        d->scrollOffset = 0;
        sendPaste(d->vt, QGuiApplication::clipboard()->text());
        update();
        event->accept();
        return;
    }

    if ((modifiers & Qt::ShiftModifier) && (key == Qt::Key_PageUp || key == Qt::Key_PageDown)) {
        d->scrollBy(key == Qt::Key_PageUp ? d->rows : -d->rows);
        update();
        event->accept();
        return;
    }

    const bool wasScrolled = d->scrollOffset != 0;
    d->scrollOffset = 0;
    int mods = modifiersOf(modifiers);
    VTermKey special = VTERM_KEY_NONE;

    switch (key) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        special = VTERM_KEY_ENTER;
        break;
    case Qt::Key_Backspace:
        special = VTERM_KEY_BACKSPACE;
        break;
    case Qt::Key_Tab:
        special = VTERM_KEY_TAB;
        break;
    case Qt::Key_Backtab:
        special = VTERM_KEY_TAB;
        mods |= VTERM_MOD_SHIFT;
        break;
    case Qt::Key_Escape:
        special = VTERM_KEY_ESCAPE;
        break;
    case Qt::Key_Up:
        special = VTERM_KEY_UP;
        break;
    case Qt::Key_Down:
        special = VTERM_KEY_DOWN;
        break;
    case Qt::Key_Left:
        special = VTERM_KEY_LEFT;
        break;
    case Qt::Key_Right:
        special = VTERM_KEY_RIGHT;
        break;
    case Qt::Key_Home:
        special = VTERM_KEY_HOME;
        break;
    case Qt::Key_End:
        special = VTERM_KEY_END;
        break;
    case Qt::Key_PageUp:
        special = VTERM_KEY_PAGEUP;
        break;
    case Qt::Key_PageDown:
        special = VTERM_KEY_PAGEDOWN;
        break;
    case Qt::Key_Insert:
        special = VTERM_KEY_INS;
        break;
    case Qt::Key_Delete:
        special = VTERM_KEY_DEL;
        break;
    default:
        if (key >= Qt::Key_F1 && key <= Qt::Key_F12) {
            special = static_cast<VTermKey>(VTERM_KEY_FUNCTION(key - Qt::Key_F1 + 1));
        }
        break;
    }

    if (special != VTERM_KEY_NONE) {
        vterm_keyboard_key(d->vt, special, static_cast<VTermModifier>(mods));
    } else if ((modifiers & terminalCtrl()) && key >= Qt::Key_A && key <= Qt::Key_Z) {
        const uint32_t letter = static_cast<uint32_t>('a' + (key - Qt::Key_A));
        vterm_keyboard_unichar(d->vt, letter, static_cast<VTermModifier>(mods));
    } else {
        for (const auto codepoint : event->text().toUcs4()) {
            vterm_keyboard_unichar(d->vt, static_cast<uint32_t>(codepoint), static_cast<VTermModifier>(mods));
        }
    }
    if (wasScrolled)
        update();
    event->accept();
}

void TerminalWidget::mousePressEvent(QMouseEvent* event)
{
    setFocus(Qt::MouseFocusReason);
    if (event->button() == Qt::MiddleButton) {
        QClipboard* clipboard = QGuiApplication::clipboard();
        if (clipboard->supportsSelection()) {
            d->scrollOffset = 0;
            sendPaste(d->vt, clipboard->text(QClipboard::Selection));
            update();
        }
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    d->anchor = cellUnder(event->position(), d->cellW, d->cellH, d->cols, d->rows);
    d->focus = d->anchor;
    d->selecting = true;
    d->hasSelection = false;
    update();
    event->accept();
}

void TerminalWidget::mouseMoveEvent(QMouseEvent* event)
{
    if (!d->selecting) {
        const QPoint cell = cellUnder(event->position(), d->cellW, d->cellH, d->cols, d->rows);
        const auto link = linkAt(d->scrollback, d->scrollOffset, d->screen, d->cols, cell.y(), cell.x());
        const LinkSpan next = link.value_or(LinkSpan {});
        if (next.row != d->hover.row || next.startCol != d->hover.startCol) {
            d->hover = next;
            if (link) {
                setCursor(Qt::PointingHandCursor);
            } else {
                unsetCursor();
            }
            update();
        }
        QWidget::mouseMoveEvent(event);
        return;
    }
    d->focus = cellUnder(event->position(), d->cellW, d->cellH, d->cols, d->rows);
    d->hasSelection = d->focus != d->anchor;
    update();
    event->accept();
}

void TerminalWidget::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton || !d->selecting) {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    d->selecting = false;
    if (d->hasSelection) {
        copySelection();
    } else if (const auto link = linkAt(d->scrollback, d->scrollOffset, d->screen, d->cols, d->anchor.y(),
                                        d->anchor.x())) {
        emit linkActivated(link->url);
        if (!isSignalConnected(QMetaMethod::fromSignal(&TerminalWidget::linkActivated))) {
            QDesktopServices::openUrl(link->url);
        }
    }
    update();
    event->accept();
}

void TerminalWidget::leaveEvent(QEvent* event)
{
    if (d->hover.row >= 0) {
        d->hover = LinkSpan {};
        unsetCursor();
        update();
    }
    QWidget::leaveEvent(event);
}

void TerminalWidget::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) {
        QWidget::mouseDoubleClickEvent(event);
        return;
    }
    const QPoint cell = cellUnder(event->position(), d->cellW, d->cellH, d->cols, d->rows);
    const int row = cell.y();
    const auto cellAt = [this, row](int col) {
        return displayedCell(d->scrollback, d->scrollOffset, d->screen, row, col);
    };
    if (!isWordCell(cellAt(cell.x()))) {
        d->hasSelection = false;
        update();
        event->accept();
        return;
    }
    int left = cell.x();
    int right = cell.x();
    while (left > 0 && isWordCell(cellAt(left - 1))) {
        --left;
    }
    while (right < d->cols - 1 && isWordCell(cellAt(right + 1))) {
        ++right;
    }
    d->anchor = QPoint(left, row);
    d->focus = QPoint(right, row);
    d->selecting = false;
    d->hasSelection = true;
    copySelection();
    update();
    event->accept();
}

void TerminalWidget::wheelEvent(QWheelEvent* event)
{
    const bool local = event->modifiers().testFlag(Qt::ShiftModifier);
    const int angle = event->angleDelta().y() == 0 && local ? event->angleDelta().x() : event->angleDelta().y();
    d->wheelAccumulator += angle;
    const int lines = d->wheelAccumulator / kWheelUnitsPerLine;
    d->wheelAccumulator -= lines * kWheelUnitsPerLine;
    if (lines != 0 && !local && d->mouseMode != VTERM_PROP_MOUSE_NONE) {
        d->wheelToProgram(lines, cellUnder(event->position(), d->cellW, d->cellH, d->cols, d->rows),
                          modifiersOf(event->modifiers()));
    } else if (lines != 0 && !local && d->altScreen) {
        d->arrowsToProgram(lines);
    } else {
        d->scrollBy(lines);
    }
    update();
    event->accept();
}

bool TerminalWidget::focusNextPrevChild(bool) { return false; }

}
