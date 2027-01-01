#include <QCoreApplication>
#include <QSettings>
#include <QTemporaryDir>
#include <QtQuickTest/quicktest.h>

int main(int argc, char **argv) {
    QTemporaryDir preferences;
    if (!preferences.isValid())
        return 2;
    QCoreApplication::setOrganizationName("FlinT Tests");
    QCoreApplication::setOrganizationDomain("tests.flint");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, preferences.path());
    return quick_test_main(argc, argv, "usb_ports", nullptr);
}
