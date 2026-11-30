#include "steam_viewer.h"

#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);
    Steam_viewer w;
    w.show();
    return QApplication::exec();
}
