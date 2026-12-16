// ============================================================================
// wishlist.h —— 願望清單（存在本機的 JSON 檔）
//
// WishlistStore 只負責「資料」：讀檔、存檔、加入、移除、更新價格。
// 它和 CheapSharkClient 一樣「完全不碰介面」，資料有變動就 emit changed()，
// 主視窗收到後自己決定怎麼重畫。
//
// 檔案位置：QStandardPaths::AppDataLocation，Windows 上是
//   C:\Users\<使用者>\AppData\Roaming\Steam_discount_viewer\wishlist.json
//
// 檔案內容：
//   {
//     "version": 1,
//     "items": [
//       { "gameID": "128", "title": "BioShock", "salePrice": 3.92, ... },
//       ...
//     ]
//   }
// ============================================================================

#ifndef WISHLIST_H
#define WISHLIST_H

#include <QObject>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include "cheapsharkclient.h"   // 要用到 Deal、GamePrice

class QJsonObject;              // 前置宣告：.h 只用到它當回傳型別，真正的 include 在 .cpp

// ----------------------------------------------------------------------------
// WishlistItem：願望清單裡的一款遊戲
//
// 用 gameID 判斷「是不是同一款遊戲」，不用 dealID：
//   dealID 是「某家商店的某次優惠」，換商店、優惠結束都會變；
//   gameID 是 CheapShark 給「遊戲本身」的代號，不會變。
// ----------------------------------------------------------------------------
struct WishlistItem
{
    QString gameID;             // 唯一識別
    QString title;
    QString steamAppID;
    QString thumb;

    // ---- 目前已知的最低價（加入時來自搜尋結果，之後由「更新價格」覆蓋）----
    QString storeID;            // 哪家商店最便宜
    QString dealID;             // 那家商店的優惠代號（前往商店用）
    double  salePrice = 0;
    double  normalPrice = 0;
    double  savings = 0;
    double  lowestEver = 0;     // 歷史最低價，0 = 還沒查過

    double    priceWhenAdded = 0;   // 加入當下的價格，之後拿來比較「降了多少」
    QDateTime addedAt;              // 加入時間
    QDateTime lastChecked;          // 上次更新價格的時間
};

class WishlistStore : public QObject
{
    Q_OBJECT

public:
    explicit WishlistStore(QObject *parent = nullptr);

    QString filePath() const { return m_path; }

    // 從檔案讀進來。檔案不存在 = 空清單，也算成功。
    // 失敗時回傳 false，原因寫進 *error（壞掉的檔案會先備份成 .bak）。
    bool load(QString *error = nullptr);

    const QList<WishlistItem> &items() const { return m_items; }
    bool contains(const QString &gameID) const { return indexOf(gameID) >= 0; }
    const WishlistItem *find(const QString &gameID) const;   // 找不到回傳 nullptr
    QStringList gameIDs() const;

    // 下面三個會修改資料：改完立刻存檔，再 emit changed()
    void add(const Deal &deal);
    void remove(const QString &gameID);
    void updatePrices(const QList<GamePrice> &prices);

signals:
    void changed();
    void errorOccurred(const QString &message);

private:
    int  indexOf(const QString &gameID) const;
    bool save();

    // 一筆資料 <-> 一個 JSON 物件
    static QJsonObject toJson(const WishlistItem &item);
    static WishlistItem fromJson(const QJsonObject &o);

    QString m_path;
    QList<WishlistItem> m_items;
};

#endif // WISHLIST_H
