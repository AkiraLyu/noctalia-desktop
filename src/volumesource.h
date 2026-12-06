/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef NOCTALIA_DESKTOP_VOLUMESOURCE_H
#define NOCTALIA_DESKTOP_VOLUMESOURCE_H

#include <QHash>
#include <QObject>
#include <QString>
#include <QVector>

#include <optional>

typedef struct _GVolumeMonitor GVolumeMonitor;
typedef struct _GMount GMount;

class QTimer;
class QWidget;

namespace NoctaliaDesktop {

enum class VolumeCategory {
    Ignored,
    InternalHardDisk,
    ExternalDisk,
    RemovableMedia,
    ConnectedServer
};

struct VolumeFilter {
    bool showHardDisks = false;
    bool showExternalDisks = true;
    bool showRemovableMedia = true;
    bool showConnectedServers = true;

    bool anyEnabled() const {
        return showHardDisks || showExternalDisks || showRemovableMedia || showConnectedServers;
    }

    bool operator==(const VolumeFilter& other) const = default;
};

struct VolumeDescriptor {
    QString name;
    QString rootUri;
    QString localPath;
    QString uriScheme;
    QString iconName;
    bool isShadowed = false;
    bool isNative = false;
    bool isRemovable = false;
    bool isMediaRemovable = false;
    bool canEject = false;
    bool canUnmount = false;
    bool canStop = false;
    bool hasDrive = false;
};

struct MountedVolumeInfo {
    QString fileName;
    QString displayName;
    QString rootUri;
    QString localPath;
    QString iconName;
    VolumeCategory category = VolumeCategory::Ignored;
    bool canEject = false;
    bool canUnmount = false;
};

// Pure classification and deterministic filename helpers (unit-testable without GIO).
class VolumeClassifier {
public:
    static constexpr const char* kVolumeMarkerKey = "X-Noctalia-Desktop-Volume";
    static constexpr const char* kVolumeCategoryKey = "X-Noctalia-Desktop-Volume-Category";

    static VolumeCategory classify(const VolumeDescriptor& desc);
    static bool shouldDisplay(VolumeCategory category, const VolumeFilter& filter);
    static QString categoryToString(VolumeCategory category);
    static QString fallbackIconName(VolumeCategory category);

    static QString shortcutFileNameForUri(const QString& rootUri);
    static bool isVolumeShortcutFileName(const QString& fileName);
};

// Read-only mounted volume tracker built on GIO GVolumeMonitor.
// Never auto-mounts volumes or opens autorun dialogs; strictly mirrors already-mounted
// GMount objects as managed XDG Link shortcuts in XDG_DESKTOP_DIR and cleans them up on exit.
class VolumeSource : public QObject {
    Q_OBJECT
public:
    explicit VolumeSource(QObject* parent = nullptr);
    ~VolumeSource() override;

    void configure(const VolumeFilter& filter, const QString& desktopDir);
    void sync();

    // Removes all noctalia-desktop managed volume shortcuts from the desktop directory.
    void cleanupAll();

    std::optional<MountedVolumeInfo> findByFileName(const QString& fileName) const;
    std::optional<MountedVolumeInfo> findByRootUri(const QString& rootUri) const;
    bool isActiveVolumeShortcut(const QString& fileName, const QString& expectedUri) const;
    QVector<MountedVolumeInfo> activeVolumes() const;

    // Asynchronously ejects (or unmounts when non-ejectable) the mounted volume matching rootUri.
    bool ejectOrUnmount(const QString& rootUri, QWidget* parent = nullptr);

Q_SIGNALS:
    void volumesChanged();

private:
    void ensureMonitor();
    void scheduleSync();
    void pruneOrphans(const QString& dir, const QHash<QString, MountedVolumeInfo>& keepByFile) const;
    bool writeShortcutIfChanged(const QString& dir, const MountedVolumeInfo& info) const;

    static bool isManagedVolumeFile(const QString& fullPath);
    static void onMountSignal(GVolumeMonitor* monitor, GMount* mount, VolumeSource* self);

    VolumeFilter filter_;
    QString desktopDir_;
    GVolumeMonitor* monitor_;
    QTimer* syncTimer_;
    QHash<QString, MountedVolumeInfo> activeByFile_;
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_VOLUMESOURCE_H
