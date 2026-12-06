/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "volumesource.h"

#include <QCryptographicHash>
#include <QDir>

namespace NoctaliaDesktop {

namespace {

bool isIgnoredVirtualScheme(const QString& scheme) {
    return scheme == QLatin1String("trash")
           || scheme == QLatin1String("computer")
           || scheme == QLatin1String("network")
           || scheme == QLatin1String("recent")
           || scheme == QLatin1String("burn")
           || scheme == QLatin1String("search")
           || scheme == QLatin1String("menu")
           || scheme == QLatin1String("admin")
           || scheme == QLatin1String("applications")
           || scheme == QLatin1String("localtest");
}

bool isRemovableDeviceScheme(const QString& scheme) {
    return scheme == QLatin1String("mtp")
           || scheme == QLatin1String("gphoto2")
           || scheme == QLatin1String("afc")
           || scheme == QLatin1String("cdda");
}

bool isNetworkServerScheme(const QString& scheme) {
    return scheme == QLatin1String("smb")
           || scheme == QLatin1String("sftp")
           || scheme == QLatin1String("ssh")
           || scheme == QLatin1String("ftp")
           || scheme == QLatin1String("ftps")
           || scheme == QLatin1String("dav")
           || scheme == QLatin1String("davs")
           || scheme == QLatin1String("nfs")
           || scheme == QLatin1String("afp")
           || scheme == QLatin1String("google-drive")
           || scheme == QLatin1String("onedrive")
           || scheme == QLatin1String("nextcloud")
           || scheme == QLatin1String("webdav");
}

bool isIgnoredSystemMountPath(const QString& rawPath) {
    if(rawPath.isEmpty()) {
        return false;
    }
    const QString path = QDir::cleanPath(rawPath);
    if(path == QLatin1String("/")
       || path == QLatin1String("/boot")
       || path == QLatin1String("/boot/efi")
       || path == QLatin1String("/efi")
       || path == QLatin1String("/home")
       || path == QLatin1String("/var")
       || path == QLatin1String("/usr")
       || path == QLatin1String("/tmp")
       || path == QLatin1String("/opt")
       || path == QLatin1String("/nix")
       || path == QLatin1String("/nix/store")
       || path == QLatin1String("/proc")
       || path == QLatin1String("/sys")
       || path == QLatin1String("/dev")
       || path == QLatin1String("/run")) {
        return true;
    }
    if(path.startsWith(QLatin1String("/proc/"))
       || path.startsWith(QLatin1String("/sys/"))
       || path.startsWith(QLatin1String("/dev/"))
       || path.startsWith(QLatin1String("/boot/"))
       || path.startsWith(QLatin1String("/snap/"))
       || path.startsWith(QLatin1String("/var/lib/"))
       || path.startsWith(QLatin1String("/var/snap/"))) {
        return true;
    }
    if(path.startsWith(QLatin1String("/run/"))
       && !path.startsWith(QLatin1String("/run/media/"))
       && !path.contains(QLatin1String("/gvfs/"))) {
        return true;
    }
    return false;
}

bool isGvfsNetworkLocalPath(const QString& rawPath) {
    if(!rawPath.contains(QLatin1String("/gvfs/"))) {
        return false;
    }
    return rawPath.contains(QLatin1String("/gvfs/smb-share:"))
           || rawPath.contains(QLatin1String("/gvfs/sftp:"))
           || rawPath.contains(QLatin1String("/gvfs/ftp:"))
           || rawPath.contains(QLatin1String("/gvfs/dav:"))
           || rawPath.contains(QLatin1String("/gvfs/nfs:"))
           || rawPath.contains(QLatin1String("/gvfs/afp-volume:"))
           || rawPath.contains(QLatin1String("/gvfs/google-drive:"))
           || rawPath.contains(QLatin1String("/gvfs/onedrive:"));
}

bool isUserMediaMountPath(const QString& rawPath) {
    const QString path = QDir::cleanPath(rawPath);
    return path.startsWith(QLatin1String("/run/media/"))
           || path.startsWith(QLatin1String("/media/"));
}

} // namespace

VolumeCategory VolumeClassifier::classify(const VolumeDescriptor& desc) {
    if(desc.isShadowed || desc.rootUri.trimmed().isEmpty()) {
        return VolumeCategory::Ignored;
    }

    const QString scheme = desc.uriScheme.trimmed().toLower();
    if(isIgnoredVirtualScheme(scheme)) {
        return VolumeCategory::Ignored;
    }
    if(isRemovableDeviceScheme(scheme)) {
        return VolumeCategory::RemovableMedia;
    }
    if(isNetworkServerScheme(scheme)) {
        return VolumeCategory::ConnectedServer;
    }
    if(!desc.isNative && !scheme.isEmpty() && scheme != QLatin1String("file")) {
        // Non-native GVFS mounts not matching pseudo/device schemes are treated as servers.
        return VolumeCategory::ConnectedServer;
    }

    if(isIgnoredSystemMountPath(desc.localPath)) {
        return VolumeCategory::Ignored;
    }
    if(isGvfsNetworkLocalPath(desc.localPath)) {
        return VolumeCategory::ConnectedServer;
    }

    if(desc.isMediaRemovable || desc.canEject) {
        return VolumeCategory::RemovableMedia;
    }
    if(desc.isRemovable || desc.canStop || isUserMediaMountPath(desc.localPath)) {
        return VolumeCategory::ExternalDisk;
    }

    if(desc.isNative && !desc.localPath.isEmpty()) {
        return VolumeCategory::InternalHardDisk;
    }
    return VolumeCategory::Ignored;
}

bool VolumeClassifier::shouldDisplay(VolumeCategory category, const VolumeFilter& filter) {
    switch(category) {
    case VolumeCategory::InternalHardDisk:
        return filter.showHardDisks;
    case VolumeCategory::ExternalDisk:
        return filter.showExternalDisks;
    case VolumeCategory::RemovableMedia:
        return filter.showRemovableMedia;
    case VolumeCategory::ConnectedServer:
        return filter.showConnectedServers;
    case VolumeCategory::Ignored:
    default:
        return false;
    }
}

QString VolumeClassifier::categoryToString(VolumeCategory category) {
    switch(category) {
    case VolumeCategory::InternalHardDisk:
        return QStringLiteral("internal");
    case VolumeCategory::ExternalDisk:
        return QStringLiteral("external");
    case VolumeCategory::RemovableMedia:
        return QStringLiteral("removable");
    case VolumeCategory::ConnectedServer:
        return QStringLiteral("server");
    case VolumeCategory::Ignored:
    default:
        return QStringLiteral("ignored");
    }
}

QString VolumeClassifier::fallbackIconName(VolumeCategory category) {
    switch(category) {
    case VolumeCategory::ConnectedServer:
        return QStringLiteral("folder-remote");
    case VolumeCategory::RemovableMedia:
        return QStringLiteral("drive-removable-media");
    case VolumeCategory::ExternalDisk:
        return QStringLiteral("drive-harddisk-usb");
    case VolumeCategory::InternalHardDisk:
    case VolumeCategory::Ignored:
    default:
        return QStringLiteral("drive-harddisk");
    }
}

QString VolumeClassifier::shortcutFileNameForUri(const QString& rootUri) {
    const QByteArray digest = QCryptographicHash::hash(rootUri.toUtf8(), QCryptographicHash::Sha1).toHex();
    return QStringLiteral("noctalia-vol-%1.desktop").arg(QString::fromLatin1(digest.left(12)));
}

bool VolumeClassifier::isVolumeShortcutFileName(const QString& fileName) {
    return fileName.startsWith(QLatin1String("noctalia-vol-"))
           && fileName.endsWith(QLatin1String(".desktop"));
}

} // namespace NoctaliaDesktop
