/*
 * Copyright (C) 2013  Hong Jen Yee (PCMan) <pcman.tw@gmail.com>
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef NOCTALIA_DESKTOP_XDGDIR_H
#define NOCTALIA_DESKTOP_XDGDIR_H

#include <QString>

namespace NoctaliaDesktop {

class XdgDir {
public:
    static QString userDirsFilePath();
    static QString readDesktopDir();
    static bool setDesktopDir(QString path);

private:
    static QString readUserDirsFile();
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_XDGDIR_H
