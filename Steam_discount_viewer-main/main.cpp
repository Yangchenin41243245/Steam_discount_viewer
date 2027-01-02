#include "steam_viewer.h"

#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);
    // 程式名稱決定願望清單存在哪個資料夾：
    //   C:\Users\<使用者>\AppData\Roaming\Steam_discount_viewer\wishlist.json
    // 明確寫出來，避免執行檔改名後找不到舊的願望清單
    a.setApplicationName("Steam_discount_viewer");
    Steam_viewer w;
    w.show();
    return QApplication::exec();
}
