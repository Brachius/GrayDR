isEmpty(GRAYDR_RYML_INCLUDE): error(GRAYDR_RYML_INCLUDE was not provided)
isEmpty(GRAYDR_RYML_C4CORE_INCLUDE): error(GRAYDR_RYML_C4CORE_INCLUDE was not provided)
isEmpty(GRAYDR_RYML_LIBRARY): error(GRAYDR_RYML_LIBRARY was not provided)
!exists($$GRAYDR_RYML_INCLUDE/ryml.hpp): error(Rapid YAML headers are missing)
!exists($$GRAYDR_RYML_C4CORE_INCLUDE/c4/substr.hpp): error(Rapid YAML c4core headers are missing)
!exists($$GRAYDR_RYML_LIBRARY): error(Rapid YAML static library is missing)

INCLUDEPATH += $$GRAYDR_RYML_INCLUDE $$GRAYDR_RYML_C4CORE_INCLUDE
LIBS += $$GRAYDR_RYML_LIBRARY
PRE_TARGETDEPS += $$GRAYDR_RYML_LIBRARY
