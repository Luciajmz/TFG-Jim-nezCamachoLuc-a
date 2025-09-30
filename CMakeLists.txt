cmake_minimum_required(VERSION 3.5)

project(interfaz_intento1 VERSION 0.1 LANGUAGES CXX)

set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

# Ajusta esta ruta si tu Qt está instalado en otro sitio
set(Qt6_DIR "C:/Qt/6.8.0/mingw_64/lib/cmake/Qt6")
set(Qt6Charts_DIR "C:/Qt/6.8.0/mingw_64/lib/cmake/Qt6Charts")

find_package(Qt6 REQUIRED COMPONENTS
    Core
    Gui
    Widgets
    Charts
    Network
    SerialPort
)

if (NOT Qt6Charts_FOUND)
    message(FATAL_ERROR "🚨 Qt6Charts NOT FOUND. Revisa la instalación.")
endif()

# ————————————————
# 1) Agregamos QXlsx como subdirectorio para compilarla
add_subdirectory(thirdparty/QXlsx/QXlsx)

# ————————————————
# 2) Creamos nuestro ejecutable (después de esto ya existe el target "interfaz_intento1")
add_executable(interfaz_intento1
    main.cpp
    mainwindow.cpp
    mainwindow.h
    mainwindow.ui


)

qt_add_resources(resources resources.qrc)

target_sources(interfaz_intento1 PRIVATE ${resources})

# ————————————————
# 3) Indicamos dónde buscar los headers de QXlsx (para #include <QXlsx/Document>)
#    Esto debe ir después de add_executable, porque antes no existe el target "interfaz_intento1".
target_include_directories(interfaz_intento1
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/QXlsx/QXlsx/header
)

# ————————————————
# 4) Finalmente enlazamos las librerías de Qt y la librería QXlsx
target_link_libraries(interfaz_intento1
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Charts
    Qt6::Network
    Qt6::SerialPort

    QXlsx             # esta es la librería que creó add_subdirectory(thirdparty/QXlsx)
)
