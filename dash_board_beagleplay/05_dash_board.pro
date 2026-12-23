QT += core gui widgets

CONFIG += c++17

TARGET = dash_board_beagleplay

DEFINES += QT_NO_DEPRECATED_WARNINGS

SOURCES += \
    dashboardpage.cpp \
    device_base.cpp \
    ethercatcontroller.cpp \
    ethercatpage.cpp \
    main.cpp \
    mainwindow.cpp \
    meterwidget.cpp \
    obd_device.cpp \
    obd_sensor.cpp \
    pagewidget.cpp \
    rpmsgreader.cpp \
    sensor_manager.cpp \
    sensorpage.cpp

HEADERS += \
    config.h \
    dashboardpage.h \
    device_base.h \
    ethercatcontroller.h \
    ethercatpage.h \
    mainwindow.h \
    meterwidget.h \
    obd_device.h \
    obd_sensor.h \
    pagewidget.h \
    rpmsgreader.h \
    sensor_interface.h \
    sensor_manager.h \
    sensorpage.h

FORMS += \
    mainwindow.ui

RESOURCES += \
    res.qrc

unix:!android: target.path = /opt/$${TARGET}/bin
!isEmpty(target.path): INSTALLS += target
