/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "volumesource.h"

#include <QDir>
#include <QFile>
#include <QIcon>
#include <QMessageBox>
#include <QPointer>
#include <QSaveFile>
#include <QTimer>
#include <QWidget>

#include <gio/gio.h>

namespace NoctaliaDesktop {

namespace {

QString resolveGIconName(GIcon* icon, VolumeCategory category) {
    if(icon && G_IS_THEMED_ICON(icon)) {
        const gchar* const* names = g_themed_icon_get_names(G_THEMED_ICON(icon));
        if(names) {
            QString first;
            for(int i = 0; names[i] != nullptr; ++i) {
                const QString candidate = QString::fromUtf8(names[i]);
                if(first.isEmpty()) {
                    first = candidate;
                }
                if(QIcon::hasThemeIcon(candidate)) {
                    return candidate;
                }
            }
            if(!first.isEmpty()) {
                return first;
            }
        }
    }
    const QString fallback = VolumeClassifier::fallbackIconName(category);
    if(QIcon::hasThemeIcon(fallback)) {
        return fallback;
    }
    return QStringLiteral("drive-harddisk");
}

QByteArray buildDesktopLinkBytes(const MountedVolumeInfo& info) {
    GKeyFile* kf = g_key_file_new();
    g_key_file_set_string(kf, "Desktop Entry", "Type", "Link");
    g_key_file_set_string(kf, "Desktop Entry", "Name", info.displayName.toUtf8().constData());
    g_key_file_set_string(kf, "Desktop Entry", "URL", info.rootUri.toUtf8().constData());
    g_key_file_set_string(kf, "Desktop Entry", "Icon", info.iconName.toUtf8().constData());
    g_key_file_set_string(kf, "Desktop Entry", VolumeClassifier::kVolumeMarkerKey, info.rootUri.toUtf8().constData());
    g_key_file_set_string(
        kf,
        "Desktop Entry",
        VolumeClassifier::kVolumeCategoryKey,
        VolumeClassifier::categoryToString(info.category).toUtf8().constData());

    gsize length = 0;
    gchar* raw = g_key_file_to_data(kf, &length, nullptr);
    QByteArray out;
    if(raw) {
        out = QByteArray(raw, static_cast<qsizetype>(length));
        g_free(raw);
    }
    g_key_file_free(kf);
    return out;
}

VolumeDescriptor describeMount(GMount* mount) {
    VolumeDescriptor desc;
    if(!mount) {
        return desc;
    }
    desc.isShadowed = g_mount_is_shadowed(mount) != FALSE;
    desc.canEject = g_mount_can_eject(mount) != FALSE;
    desc.canUnmount = g_mount_can_unmount(mount) != FALSE;

    if(gchar* rawName = g_mount_get_name(mount)) {
        desc.name = QString::fromUtf8(rawName).trimmed();
        g_free(rawName);
    }

    if(GFile* root = g_mount_get_root(mount)) {
        desc.isNative = g_file_is_native(root) != FALSE;
        if(gchar* uri = g_file_get_uri(root)) {
            desc.rootUri = QString::fromUtf8(uri);
            g_free(uri);
        }
        if(gchar* path = g_file_get_path(root)) {
            desc.localPath = QString::fromUtf8(path);
            g_free(path);
        }
        if(gchar* scheme = g_file_get_uri_scheme(root)) {
            desc.uriScheme = QString::fromUtf8(scheme);
            g_free(scheme);
        }
        g_object_unref(root);
    }

    if(GDrive* drive = g_mount_get_drive(mount)) {
        desc.hasDrive = true;
        desc.isRemovable = g_drive_is_removable(drive) != FALSE;
        desc.isMediaRemovable = g_drive_is_media_removable(drive) != FALSE;
        desc.canStop = g_drive_can_stop(drive) != FALSE;
        g_object_unref(drive);
    }

    return desc;
}

struct EjectContext {
    QPointer<QWidget> parent;
    QString displayName;
    bool isEject = false;
};

void onEjectOrUnmountFinished(GObject* sourceObject, GAsyncResult* res, gpointer userData) {
    auto* ctx = static_cast<EjectContext*>(userData);
    GMount* mount = G_MOUNT(sourceObject);
    GError* err = nullptr;
    const gboolean ok = ctx->isEject
                            ? g_mount_eject_with_operation_finish(mount, res, &err)
                            : g_mount_unmount_with_operation_finish(mount, res, &err);
    if(!ok && err) {
        if(!g_error_matches(err, G_IO_ERROR, G_IO_ERROR_CANCELLED)
           && !g_error_matches(err, G_IO_ERROR, G_IO_ERROR_FAILED_HANDLED)) {
            const QString title = ctx->isEject
                                      ? QObject::tr("Could Not Eject Volume")
                                      : QObject::tr("Could Not Unmount Volume");
            const QString msg = QObject::tr("Failed to detach \"%1\":\n%2")
                                    .arg(ctx->displayName, QString::fromUtf8(err->message));
            QMessageBox::warning(ctx->parent.data(), title, msg);
        }
        g_error_free(err);
    }
    delete ctx;
}

} // namespace

VolumeSource::VolumeSource(QObject* parent)
    : QObject(parent),
      filter_(),
      desktopDir_(),
      monitor_(nullptr),
      syncTimer_(new QTimer(this)),
      activeByFile_() {
    syncTimer_->setSingleShot(true);
    syncTimer_->setInterval(150);
    connect(syncTimer_, &QTimer::timeout, this, &VolumeSource::sync);
}

VolumeSource::~VolumeSource() {
    if(syncTimer_) {
        syncTimer_->stop();
    }
    if(monitor_) {
        g_signal_handlers_disconnect_by_data(monitor_, this);
        g_object_unref(monitor_);
        monitor_ = nullptr;
    }
}

void VolumeSource::ensureMonitor() {
    if(monitor_) {
        return;
    }
    monitor_ = g_volume_monitor_get();
    if(monitor_) {
        // Strictly read-only observation of already-mounted GMount objects.
        g_signal_connect(monitor_, "mount-added", G_CALLBACK(onMountSignal), this);
        g_signal_connect(monitor_, "mount-changed", G_CALLBACK(onMountSignal), this);
        g_signal_connect(monitor_, "mount-removed", G_CALLBACK(onMountSignal), this);
    }
}

void VolumeSource::onMountSignal(GVolumeMonitor* /*monitor*/, GMount* /*mount*/, VolumeSource* self) {
    if(self) {
        self->scheduleSync();
    }
}

void VolumeSource::scheduleSync() {
    if(syncTimer_) {
        syncTimer_->start();
    }
}

void VolumeSource::configure(const VolumeFilter& filter, const QString& desktopDir) {
    const QString cleanedDir = QDir::cleanPath(desktopDir);
    if(!desktopDir_.isEmpty() && desktopDir_ != cleanedDir) {
        // Remove managed volume links from the previous XDG_DESKTOP_DIR before switching.
        pruneOrphans(desktopDir_, {});
    }
    filter_ = filter;
    desktopDir_ = cleanedDir;

    if(filter_.anyEnabled()) {
        ensureMonitor();
    }
    sync();
}

bool VolumeSource::isManagedVolumeFile(const QString& fullPath) {
    GKeyFile* kf = g_key_file_new();
    bool managed = false;
    if(g_key_file_load_from_file(kf, fullPath.toUtf8().constData(), G_KEY_FILE_NONE, nullptr)) {
        managed = g_key_file_has_key(kf, "Desktop Entry", VolumeClassifier::kVolumeMarkerKey, nullptr) != FALSE;
    }
    g_key_file_free(kf);
    return managed;
}

void VolumeSource::pruneOrphans(const QString& dir, const QHash<QString, MountedVolumeInfo>& keepByFile) const {
    if(dir.isEmpty()) {
        return;
    }
    const QDir desktopDir(dir);
    if(!desktopDir.exists()) {
        return;
    }
    const QStringList entries = desktopDir.entryList(
        {QStringLiteral("noctalia-vol-*.desktop")},
        QDir::Files | QDir::NoDotAndDotDot);
    for(const QString& fileName : entries) {
        if(!VolumeClassifier::isVolumeShortcutFileName(fileName) || keepByFile.contains(fileName)) {
            continue;
        }
        const QString fullPath = desktopDir.filePath(fileName);
        if(isManagedVolumeFile(fullPath)) {
            QFile::remove(fullPath);
        }
    }
}

bool VolumeSource::writeShortcutIfChanged(const QString& dir, const MountedVolumeInfo& info) const {
    const QString fullPath = dir + QLatin1Char('/') + info.fileName;
    const QByteArray desired = buildDesktopLinkBytes(info);
    if(desired.isEmpty()) {
        return false;
    }

    QFile existing(fullPath);
    if(existing.exists() && existing.open(QIODevice::ReadOnly)) {
        if(existing.readAll() == desired) {
            return false;
        }
    }

    QSaveFile out(fullPath);
    if(!out.open(QIODevice::WriteOnly)) {
        return false;
    }
    out.write(desired);
    return out.commit();
}

void VolumeSource::sync() {
    if(desktopDir_.isEmpty() || !QDir(desktopDir_).exists()) {
        activeByFile_.clear();
        return;
    }

    QHash<QString, MountedVolumeInfo> next;
    if(filter_.anyEnabled()) {
        ensureMonitor();
        if(monitor_) {
            GList* mounts = g_volume_monitor_get_mounts(monitor_);
            for(GList* l = mounts; l != nullptr; l = l->next) {
                GMount* mount = G_MOUNT(l->data);
                const VolumeDescriptor desc = describeMount(mount);
                const VolumeCategory cat = VolumeClassifier::classify(desc);
                if(!VolumeClassifier::shouldDisplay(cat, filter_)) {
                    continue;
                }

                MountedVolumeInfo info;
                info.rootUri = desc.rootUri;
                info.localPath = desc.localPath;
                info.displayName = desc.name.isEmpty() ? desc.rootUri : desc.name;
                info.fileName = VolumeClassifier::shortcutFileNameForUri(info.rootUri);
                info.category = cat;
                info.canEject = desc.canEject;
                info.canUnmount = desc.canUnmount;

                GIcon* icon = g_mount_get_icon(mount);
                info.iconName = resolveGIconName(icon, cat);
                if(icon) {
                    g_object_unref(icon);
                }

                next.insert(info.fileName, std::move(info));
            }
            g_list_free_full(mounts, g_object_unref);
        }
    }

    bool changed = (next.size() != activeByFile_.size());
    for(auto it = next.constBegin(); it != next.constEnd(); ++it) {
        if(writeShortcutIfChanged(desktopDir_, it.value())) {
            changed = true;
        }
        auto prevIt = activeByFile_.constFind(it.key());
        if(prevIt == activeByFile_.constEnd()
           || prevIt->displayName != it->displayName
           || prevIt->canEject != it->canEject
           || prevIt->canUnmount != it->canUnmount
           || prevIt->iconName != it->iconName) {
            changed = true;
        }
    }

    pruneOrphans(desktopDir_, next);
    activeByFile_ = std::move(next);

    if(changed) {
        Q_EMIT volumesChanged();
    }
}

void VolumeSource::cleanupAll() {
    if(syncTimer_) {
        syncTimer_->stop();
    }
    if(!desktopDir_.isEmpty()) {
        pruneOrphans(desktopDir_, {});
    }
    activeByFile_.clear();
}

std::optional<MountedVolumeInfo> VolumeSource::findByFileName(const QString& fileName) const {
    auto it = activeByFile_.constFind(fileName);
    if(it != activeByFile_.constEnd()) {
        return it.value();
    }
    return std::nullopt;
}

std::optional<MountedVolumeInfo> VolumeSource::findByRootUri(const QString& rootUri) const {
    for(auto it = activeByFile_.constBegin(); it != activeByFile_.constEnd(); ++it) {
        if(it->rootUri == rootUri) {
            return it.value();
        }
    }
    return std::nullopt;
}

bool VolumeSource::isActiveVolumeShortcut(const QString& fileName, const QString& expectedUri) const {
    auto it = activeByFile_.constFind(fileName);
    return it != activeByFile_.constEnd() && it->rootUri == expectedUri;
}

QVector<MountedVolumeInfo> VolumeSource::activeVolumes() const {
    QVector<MountedVolumeInfo> list;
    list.reserve(activeByFile_.size());
    for(auto it = activeByFile_.constBegin(); it != activeByFile_.constEnd(); ++it) {
        list.push_back(it.value());
    }
    return list;
}

bool VolumeSource::ejectOrUnmount(const QString& rootUri, QWidget* parent) {
    if(rootUri.isEmpty()) {
        return false;
    }
    ensureMonitor();
    if(!monitor_) {
        return false;
    }

    GMount* target = nullptr;
    QString displayName = rootUri;
    GList* mounts = g_volume_monitor_get_mounts(monitor_);
    for(GList* l = mounts; l != nullptr; l = l->next) {
        GMount* mount = G_MOUNT(l->data);
        if(GFile* root = g_mount_get_root(mount)) {
            if(gchar* uri = g_file_get_uri(root)) {
                if(QString::fromUtf8(uri) == rootUri) {
                    target = G_MOUNT(g_object_ref(mount));
                    if(gchar* name = g_mount_get_name(mount)) {
                        displayName = QString::fromUtf8(name);
                        g_free(name);
                    }
                }
                g_free(uri);
            }
            g_object_unref(root);
        }
        if(target) {
            break;
        }
    }
    g_list_free_full(mounts, g_object_unref);

    if(!target) {
        return false;
    }

    const bool canEject = g_mount_can_eject(target) != FALSE;
    const bool canUnmount = g_mount_can_unmount(target) != FALSE;
    if(!canEject && !canUnmount) {
        g_object_unref(target);
        return false;
    }

    auto* ctx = new EjectContext{QPointer<QWidget>(parent), displayName, canEject};
    if(canEject) {
        g_mount_eject_with_operation(target, G_MOUNT_UNMOUNT_NONE, nullptr, nullptr, onEjectOrUnmountFinished, ctx);
    }
    else {
        g_mount_unmount_with_operation(target, G_MOUNT_UNMOUNT_NONE, nullptr, nullptr, onEjectOrUnmountFinished, ctx);
    }
    g_object_unref(target);
    return true;
}

} // namespace NoctaliaDesktop
