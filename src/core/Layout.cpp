/** @file Layout.cpp
 * @brief Strict serialization, per-window capture and topology conversion. No KWin or SQL dependencies.
 */
#include "Layout.h"
#include <QJsonDocument>
#include <algorithm>
#include <cmath>

namespace Restore
{
bool usable(QRectF r) noexcept
{
    // Negative origins are legitimate on monitors left of the primary output.
    return r.isValid() && std::abs(r.x()) < 100000 && std::abs(r.y()) < 100000 && r.width() < 100000 &&
           r.height() < 100000;
}

WindowGeometryTracker::WindowGeometryTracker(QRectF previous) noexcept
{
    if (usable(previous))
        normal = previous;
}

CaptureResult WindowGeometryTracker::capture(QRectF frame, bool requested, bool active) noexcept
{
    // On 6.6.7 frameGeometryChanged can precede fullScreenChanged in both directions.
    if (requested != active)
        return CaptureResult::FullscreenPending;
    if (active)
        return CaptureResult::FullscreenActive;
    if (!usable(frame))
        return CaptureResult::InvalidGeometry;
    if (normal == frame)
        return CaptureResult::Unchanged;
    normal = frame;
    return CaptureResult::Accepted;
}

std::optional<QRectF> WindowGeometryTracker::normalFrame() const noexcept
{
    return normal;
}

QString normalize(QString app)
{
    app = app.section('/', -1).trimmed().toCaseFolded();
    if (app.endsWith(".desktop"))
        app.chop(8);
    return app;
}

void removeLogoutSurfaces(Layout &layout)
{
    // Plasma can report a normal, pinned surface on each output before session freeze.
    // These shell surfaces never reopen. Keep ordinary applications on all desktops eligible.
    for (auto it = layout.windows.begin(); it != layout.windows.end();) {
        if (it->app == QStringLiteral("ksmserver-logout-greeter") && it->desktops.isEmpty())
            it = layout.windows.erase(it);
        else
            ++it;
    }
}

QJsonArray rect(QRectF r)
{
    return {r.x(), r.y(), r.width(), r.height()};
}

QRectF rectangle(QJsonValue value)
{
    auto a = value.toArray();
    if (a.size() != 4)
        return {};
    for (const auto &v : a)
        if (!v.isDouble())
            return {};
    return {a[0].toDouble(), a[1].toDouble(), a[2].toDouble(), a[3].toDouble()};
}

QJsonObject encode(const Slot &s)
{
    QJsonObject value{{"app", s.app},
                      {"role", s.role},
                      {"hint", s.hint},
                      {"key", s.key},
                      {"desktops", QJsonArray::fromStringList(s.desktops)},
                      {"output", s.output},
                      {"area", rect(s.area)},
                      {"frame", rect(s.frame)},
                      {"tile", rect(s.tile)},
                      {"quick", s.quick},
                      {"maximize", s.maximize},
                      {"minimized", s.minimized}};
    // Keep the canonical encoding of pre-0.0.2 revisions when no extra evidence exists.
    if (!s.parts.isEmpty())
        value["parts"] = QJsonArray::fromStringList(s.parts);
    if (!s.instance.isEmpty())
        value["instance"] = s.instance;
    return value;
}

/// Validate a stored SHA-256 fingerprint on any thread. Reject noncanonical or raw strings without I/O.
static bool fingerprint(const QString &value)
{
    return value.size() == 64 && QByteArray::fromHex(value.toLatin1()).toHex() == value.toLatin1();
}

std::optional<Slot> decode(QJsonObject v)
{
    Slot s;
    s.app = v.value("app").toString();
    s.role = v.value("role").toString();
    s.hint = v.value("hint").toString();
    s.instance = v.value("instance").toString();
    if (!s.instance.isEmpty() && !fingerprint(s.instance))
        return {};
    for (const auto &part : v.value("parts").toArray()) {
        if (s.hint.isEmpty() || s.parts.size() >= 8 || !fingerprint(part.toString()) ||
            s.parts.contains(part.toString()))
            return {};
        s.parts.append(part.toString());
    }
    s.key = v.value("key").toString();
    s.output = v.value("output").toString();
    for (auto id : v.value("desktops").toArray()) {
        if (id.toString().isEmpty() || s.desktops.contains(id.toString()))
            return {};
        s.desktops.append(id.toString());
    }
    s.area = rectangle(v.value("area"));
    s.frame = rectangle(v.value("frame"));
    s.tile = rectangle(v.value("tile"));
    s.quick = v.value("quick").toInt();
    s.maximize = v.value("maximize").toInt();
    s.minimized = v.value("minimized").toBool();
    // Round-trip equality rejects missing booleans, coerced types and unknown fields.
    if (encode(s) != v || s.app.isEmpty() || normalize(s.app) != s.app || s.output.isEmpty() ||
        !usable(s.frame) || !usable(s.area) || s.maximize < 0 || s.maximize > 3 || s.quick < 0 ||
        s.quick > 15 || (s.quick & 3) == 3 || (s.quick & 12) == 12 ||
        (s.tile != QRectF() && (!usable(s.tile) || !QRectF(0, 0, 1, 1).contains(s.tile) || s.quick)) ||
        (s.maximize && (s.quick || s.tile.isValid())))
        return {};
    return s;
}

QByteArray serialize(const Layout &layout)
{
    QJsonObject names, windows;
    for (auto [id, name] : layout.names.asKeyValueRange())
        names.insert(id, name);
    for (auto [id, s] : layout.windows.asKeyValueRange())
        windows.insert(id, encode(s));
    return QJsonDocument(QJsonObject{{"schema", 1}, {"names", names}, {"windows", windows}})
        .toJson(QJsonDocument::Compact);
}

std::optional<Layout> parse(const QByteArray &bytes)
{
    if (bytes.size() > 4 * 1024 * 1024)
        return {};
    auto root = QJsonDocument::fromJson(bytes).object();
    auto names = root.value("names").toObject();
    auto windows = root.value("windows").toObject();
    if (root.value("schema") != 1 || names.empty() || names.size() > 128 || windows.size() > MaxWindows ||
        !root.value("windows").isObject())
        return {};
    Layout layout;
    for (auto i = names.begin(); i != names.end(); ++i) {
        if (i.key().isEmpty() || !i.value().isString())
            return {};
        layout.names.insert(i.key(), i.value().toString());
    }
    for (auto i = windows.begin(); i != windows.end(); ++i) {
        auto s = decode(i.value().toObject());
        if (i.key().isEmpty() || !s)
            return {};
        for (const auto &d : s->desktops)
            if (!layout.names.contains(d))
                return {};
        layout.windows.insert(i.key(), *s);
    }
    return layout;
}

bool resolveDesktops(Slot &target, const Layout &saved, const Layout &live)
{
    QStringList resolved;
    for (auto id : target.desktops) {
        if (!live.names.contains(id)) {
            auto name = saved.names.value(id);
            if (name.isEmpty() || saved.names.keys(name).size() != 1 || live.names.keys(name).size() != 1)
                return false;
            id = live.names.key(name);
        }
        if (resolved.contains(id))
            return false;
        resolved.append(id);
    }
    target.desktops = resolved;
    return true;
}

QRectF project(QRectF frame, QRectF from, QRectF to, QSizeF minimum)
{
    if (!usable(frame) || !usable(from) || !usable(to) || !minimum.isValid() ||
        minimum.width() > to.width() || minimum.height() > to.height())
        return {};
    const double sx = to.width() / from.width(), sy = to.height() / from.height();
    const auto w = std::clamp(frame.width() * sx, minimum.width(), to.width());
    const auto h = std::clamp(frame.height() * sy, minimum.height(), to.height());
    // Clamp offsets before adding the origin to avoid reversed bounds due to rounding.
    return {to.x() + std::clamp((frame.x() - from.x()) * sx, 0., to.width() - w),
            to.y() + std::clamp((frame.y() - from.y()) * sy, 0., to.height() - h), w, h};
}

bool near(QRectF a, QRectF b) noexcept
{
    return usable(a) && usable(b) && std::abs(a.left() - b.left()) <= 2 &&
           std::abs(a.right() - b.right()) <= 2 && std::abs(a.top() - b.top()) <= 2 &&
           std::abs(a.bottom() - b.bottom()) <= 2;
}
} // namespace Restore
