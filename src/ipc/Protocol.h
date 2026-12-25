/** @file Protocol.h
 * @brief Private session-bus protocol. Version 1 sends complete inventories and correlated replies.
 */
#pragma once
#include <QJsonDocument>
#include <QJsonObject>
namespace Restore
{
inline constexpr auto Service = "org.kde.WorkspaceRestore"; ///< Helper's session bus name.
inline constexpr auto Path = "/WorkspaceRestore";           ///< Single exported control object.
inline constexpr auto Api = "org.kde.WorkspaceRestore1"; ///< Protocol interface and compatibility boundary.
/// Encode one command envelope on the calling thread. Never include raw captions.
inline QByteArray wire(const QJsonObject &message)
{
    return QJsonDocument(message).toJson(QJsonDocument::Compact);
}
/// Reject malformed or oversized messages on the calling thread by returning an empty object.
inline QJsonObject unpack(const QByteArray &bytes)
{
    return bytes.size() > 6 * 1024 * 1024 ? QJsonObject{} : QJsonDocument::fromJson(bytes).object();
}
} // namespace Restore
