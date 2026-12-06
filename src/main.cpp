/*
 * Copyright (C) 2013  Hong Jen Yee (PCMan) <pcman.tw@gmail.com>
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "application.h"

int main(int argc, char** argv) {
    // Ensure Qt's GLib event loop integration stays enabled for GIO/GVFS file monitoring.
    qunsetenv("QT_NO_GLIB");

    NoctaliaDesktop::Application app(argc, argv);
    app.init();
    return app.exec();
}
