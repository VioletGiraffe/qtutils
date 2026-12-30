# QAbstractFileEngineHandler (cthemeiconhandler.*) is private API; the include path is needed to
# compile this module and any app that includes the handler's header. No link dependency involved.
QT += core-private

# Consumer requirement, not propagated by the static lib: QT += svg in the app's .pro if it uses
# CTintedSvgIconEngine. SVGs in stylesheets need only one of Qt's SVG plugins at run time (docs/qt-styling-quirks.md).
HEADERS += \
    $$PWD/cbasepalette.h \
    $$PWD/colorutils.h \
    $$PWD/cstylefixups.h \
    $$PWD/cstylesheettokens.h \
    $$PWD/csyntaxpalette.h \
    $$PWD/cthemecontroller.h \
    $$PWD/cthemeiconhandler.h \
    $$PWD/ctintedsvgiconengine.h \
    $$PWD/widgetcolorreport.h

SOURCES += \
    $$PWD/cbasepalette.cpp \
    $$PWD/cstylefixups.cpp \
    $$PWD/cstylesheettokens.cpp \
    $$PWD/csyntaxpalette.cpp \
    $$PWD/cthemecontroller.cpp \
    $$PWD/cthemeiconhandler.cpp \
    $$PWD/ctintedsvgiconengine.cpp \
    $$PWD/widgetcolorreport.cpp
