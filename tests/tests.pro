# The tests with every library they link, for a standalone build. The dependencies are checked out beside qtutils.
# A host repository's test project builds tests/qtutils_test directly: it builds these libraries itself.

TEMPLATE = subdirs

SUBDIRS = qtutils_test qtutils cpputils catch2-runner

qtutils.file = ../qtutils.pro
cpputils.subdir = ../../cpputils
catch2-runner.subdir = ../../cpp-template-utils/3rdparty/catch2

qtutils.depends = cpputils
qtutils_test.depends = qtutils cpputils catch2-runner
