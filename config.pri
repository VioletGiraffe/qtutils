# Compiler settings of the library and its tests
# A host repository's global.pri, where there is one, replaces the standalone settings; the platform flags below apply in both builds

CONFIG += strict_c++

mac* | linux* | freebsd {
	CONFIG(release, debug|release):CONFIG *= Release optimize_full
	CONFIG(debug, debug|release):CONFIG *= Debug
}

exists($$PWD/../global.pri) {
	include($$PWD/../global.pri)
} else {
	CONFIG += c++2b
	win*:QMAKE_CXXFLAGS_WARN_ON = /W4

	mac*{
		# Qt frameworks as system headers: moc output includes them outside DISABLE_COMPILER_WARNINGS
		QMAKE_CXXFLAGS += -iframework $$[QT_INSTALL_LIBS]

		# Qt 6.9 headers use ARM ACLE intrinsics without including arm_acle.h
		contains(QMAKE_HOST.arch, arm64)|contains(QMAKE_APPLE_DEVICE_ARCHS, arm64) {
			QMAKE_CXXFLAGS += -include arm_acle.h
		}
	}
}

win*{
	QMAKE_CXXFLAGS += /MP /Zi
	Debug:QMAKE_CXXFLAGS += /JMC
	QMAKE_CXXFLAGS += /std:c++latest /permissive- /Zc:__cplusplus /utf-8
	DEFINES += WIN32_LEAN_AND_MEAN NOMINMAX
	QMAKE_CXXFLAGS_WARN_ON += /wd4251
	QMAKE_CXXFLAGS_WARN_ON += /we4715 /we4716 # not all control paths return a value / must return a value
	QMAKE_CXXFLAGS_WARN_ON += /we4172         # returning address of local variable or temporary
	QMAKE_CXXFLAGS_WARN_ON += /we4700         # uninitialized local variable used
	QMAKE_CXXFLAGS_WARN_ON += /we4477         # printf format string does not match the argument
	QMAKE_CXXFLAGS_WARN_ON += /we4551         # function call missing argument list
	QMAKE_CXXFLAGS_WARN_ON += /we4552 /we4553 # operator has no effect; did you intend '='?

	Debug:QMAKE_LFLAGS += /INCREMENTAL
	Release:QMAKE_LFLAGS += /OPT:REF /OPT:ICF
	*msvc*{
		QMAKE_CXXFLAGS += /FS
	}
}

linux*|mac*|freebsd{
	QMAKE_CXXFLAGS_WARN_ON += -pedantic-errors
	QMAKE_CFLAGS_WARN_ON += -pedantic-errors

	QMAKE_CXXFLAGS_WARN_ON *= -Wall -Wextra -Wnon-virtual-dtor -Woverloaded-virtual -Wcast-qual -Wdouble-promotion -Wfloat-conversion -Wundef
	QMAKE_CXXFLAGS_WARN_ON *= -Wformat=2 -Wextra-semi -Wzero-as-null-pointer-constant -Wfloat-equal -Wredundant-decls -Wvla
	QMAKE_CXXFLAGS_WARN_ON *= -Wno-missing-field-initializers

	QMAKE_CXXFLAGS_WARN_ON *= -Werror=return-type -Werror=uninitialized -Werror=delete-non-virtual-dtor -Werror=address
	QMAKE_CXXFLAGS_WARN_ON *= -Werror=sizeof-pointer-div -Werror=sizeof-pointer-memaccess

	contains(QMAKE_COMPILER, clang) {
		QMAKE_CXXFLAGS_WARN_ON *= -Wshadow-all -Wcast-align -Wcomma -Wconditional-uninitialized -Wheader-hygiene -Wloop-analysis -Wextra-semi-stmt -Wunreachable-code-aggressive
		QMAKE_CXXFLAGS_WARN_ON *= -Wno-shadow-uncaptured-local # flags every [x = std::move(x)] init-capture
		QMAKE_CXXFLAGS_WARN_ON *= -Wshorten-64-to-32 -Wmissing-prototypes -Wmissing-variable-declarations
		QMAKE_CXXFLAGS_WARN_ON *= -Wimplicit-fallthrough -Wsuggest-override
		QMAKE_CXXFLAGS_WARN_ON *= -Werror=return-stack-address -Werror=infinite-recursion
	} else {
		QMAKE_CXXFLAGS_WARN_ON *= -Wshadow -Wcast-align=strict -Wduplicated-cond -Wduplicated-branches -Wlogical-op -Wnull-dereference
		QMAKE_CXXFLAGS_WARN_ON *= -Wsuggest-override -Wmissing-declarations -Wmismatched-tags -Wunused-const-variable=1
		QMAKE_CXXFLAGS_WARN_ON *= -Werror=return-local-addr -Werror=memset-transposed-args -Werror=nonnull-compare -Werror=mismatched-new-delete -Werror=infinite-recursion
		QMAKE_CXXFLAGS_WARN_ON *= -Wcatch-value=3 -Werror=catch-value # -Werror=catch-value on its own would only enable level 1
		QMAKE_CXXFLAGS_WARN_ON *= -Wno-maybe-uninitialized # False positives on std::optional and std::expected
	}

	Release:DEFINES += NDEBUG=1
	Debug:DEFINES += _DEBUG
}
