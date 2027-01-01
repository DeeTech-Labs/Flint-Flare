#include <QCoreApplication>
#include <QDir>
#include <QSettings>
#include <QtQuickTest/quicktest.h>

int main(int argc, char **argv) {
    QCoreApplication::setOrganizationName("FlinT Tests");
    QCoreApplication::setOrganizationDomain("tests.flint");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, QDir::currentPath());
    return quick_test_main(argc, argv, "usb_ports", nullptr);
}
