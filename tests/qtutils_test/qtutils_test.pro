TEMPLATE = app
CONFIG += console
TARGET = qtutils_test

QT = core gui widgets
linux*|freebsd:QT += dbus # utils/filemanager.cpp

include(../../config.pri)

# global.pri's LTO removed: only tests with benchmarks use LTO
# MSVC keeps /GL and /LTCG: linking the /GL-built qtutils and cpputils forces LTCG
QMAKE_CFLAGS   -= -flto=auto -ffat-lto-objects -flto=thin
QMAKE_CXXFLAGS -= -flto=auto -ffat-lto-objects -flto=thin
QMAKE_LFLAGS   -= -flto=auto -flto=thin

Release:OUTPUT_DIR=release
Debug:OUTPUT_DIR=debug

DESTDIR  = ../../../bin/$${OUTPUT_DIR}
OBJECTS_DIR = ../../../build/$${OUTPUT_DIR}/$${TARGET}
MOC_DIR     = ../../../build/$${OUTPUT_DIR}/$${TARGET}
UI_DIR      = ../../../build/$${OUTPUT_DIR}/$${TARGET}
RCC_DIR     = ../../../build/$${OUTPUT_DIR}/$${TARGET}

# The dependencies are checked out beside qtutils
INCLUDEPATH += \
	../.. \
	../../../cpputils \
	../../../cpp-template-utils

LIBS += -L$${DESTDIR} -lqtutils -lcpputils
include(../../../cpputils/dependencies.pri)
include(../../../cpp-template-utils/3rdparty/catch2/catch2.pri)

mac*|linux*|freebsd{
	PRE_TARGETDEPS += $${DESTDIR}/libqtutils.a $${DESTDIR}/libcpputils.a
}

HEADERS += backgroundsearch_waiting.h

SOURCES += \
	main.cpp \
	aboutdialog_test.cpp \
	appimagedesktopentry_test.cpp \
	backgroundtextsearch_test.cpp \
	backgroundtextlayout_test.cpp \
	displayformatting_test.cpp \
	exactsizeiconengine_test.cpp \
	filemanager_test.cpp \
	findbar_test.cpp \
	findmatchespopup_test.cpp \
	headersortmarkstyle_test.cpp \
	historylist_test.cpp \
	imagescaling_test.cpp \
	imageviewerwidget_test.cpp \
	lightningfastviewercolumns_test.cpp \
	lightningfastviewersearch_test.cpp \
	linebreakindex_test.cpp \
	listmarkers_test.cpp \
	markdownimport_test.cpp \
	markdownwriter_test.cpp \
	scrollbarmarks_test.cpp \
	naturalsort_test.cpp \
	pagedtext_test.cpp \
	pagedtextviewer_test.cpp \
	rowselection_test.cpp \
	scopedapplicationlog_test.cpp \
	textblockdecoder_test.cpp \
	textblocksearch_test.cpp \
	texteditsearch_test.cpp \
	textmatcher_test.cpp \
	wheelstepcounter_test.cpp \
	widgetutils_test.cpp \
	wrappedtext_test.cpp
