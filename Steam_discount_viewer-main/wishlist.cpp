// ============================================================================
// wishlist.cpp
//
// 讀檔：檔案 → QByteArray → QJsonDocument → QJsonObject → 一筆一筆 WishlistItem
// 存檔：反過來，WishlistItem → QJsonObject → QJsonArray → QJsonDocument → 檔案
//
// 和 CheapSharkClient 解析網路回應是同一套 JSON 類別，只是資料來源從網路換成檔案，
// 而且這次我們也要「寫」JSON。
// ============================================================================

#include "wishlist.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

// 檔案格式版本。之後如果欄位大改，可以看這個數字決定怎麼讀舊檔。
static const int FILE_VERSION = 1;

WishlistStore::WishlistStore(QObject *parent)
    : QObject(parent)
{
    // AppDataLocation 會依照 applicationName 決定資料夾（見 main.cpp）
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    m_path = dir + "/wishlist.json";
}

// ----------------------------------------------------------------------------
// WishlistItem <-> QJsonObject
// 寫入：obj["名稱"] = 值；讀取：o["名稱"].toString() / toDouble()
// 時間用 ISO 8601 文字存（例如 "2026-12-16T10:00:00"），人打開檔案也看得懂。
// ----------------------------------------------------------------------------
QJsonObject WishlistStore::toJson(const WishlistItem &item)
{
    QJsonObject o;
    o["gameID"]         = item.gameID;
    o["title"]          = item.title;
    o["steamAppID"]     = item.steamAppID;
    o["thumb"]          = item.thumb;
    o["storeID"]        = item.storeID;
    o["dealID"]         = item.dealID;
    o["salePrice"]      = item.salePrice;      // 我們自己存的就用真正的數字，不學 CheapShark 用字串
    o["normalPrice"]    = item.normalPrice;
    o["savings"]        = item.savings;
    o["lowestEver"]     = item.lowestEver;
    o["priceWhenAdded"] = item.priceWhenAdded;
    o["addedAt"]        = item.addedAt.toString(Qt::ISODate);
    o["lastChecked"]    = item.lastChecked.toString(Qt::ISODate);
    return o;
}

WishlistItem WishlistStore::fromJson(const QJsonObject &o)
{
    WishlistItem item;
    item.gameID         = o["gameID"].toString();
    item.title          = o["title"].toString();
    item.steamAppID     = o["steamAppID"].toString();
    item.thumb          = o["thumb"].toString();
    item.storeID        = o["storeID"].toString();
    item.dealID         = o["dealID"].toString();
    item.salePrice      = o["salePrice"].toDouble();
    item.normalPrice    = o["normalPrice"].toDouble();
    item.savings        = o["savings"].toDouble();
    item.lowestEver     = o["lowestEver"].toDouble();
    item.priceWhenAdded = o["priceWhenAdded"].toDouble();
    item.addedAt        = QDateTime::fromString(o["addedAt"].toString(), Qt::ISODate);
    item.lastChecked    = QDateTime::fromString(o["lastChecked"].toString(), Qt::ISODate);
    return item;
}

// ============================================================================
// 讀檔
// ============================================================================
bool WishlistStore::load(QString *error)
{
    m_items.clear();

    QFile file(m_path);
    if (!file.exists())
        return true;            // 第一次執行，還沒有檔案，空清單就好

    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = "無法開啟願望清單檔案：" + file.errorString();
        return false;
    }
    const QByteArray raw = file.readAll();
    file.close();

    // fromJson 的第二個參數可以拿到「哪裡寫錯了」
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        // 檔案壞了：先備份一份，避免下次存檔時把使用者的資料蓋掉
        const QString backup = m_path + ".bak";
        QFile::remove(backup);              // copy 不會覆蓋已存在的檔案，所以先刪
        QFile::copy(m_path, backup);
        if (error)
            *error = QString("願望清單檔案格式錯誤（%1），已備份到：\n%2")
                         .arg(parseError.errorString(), QDir::toNativeSeparators(backup));
        return false;
    }

    // 最外層 { "version": 1, "items": [ ... ] }
    const QJsonArray arr = doc.object()["items"].toArray();
    for (const QJsonValue &v : arr) {
        const WishlistItem item = fromJson(v.toObject());
        if (!item.gameID.isEmpty() && !contains(item.gameID))   // 略過壞掉或重複的
            m_items.append(item);
    }
    return true;
}

// ============================================================================
// 存檔
//
// 用 QSaveFile 而不是 QFile：QSaveFile 會先寫到暫存檔，全部寫完 commit() 時
// 才一次換掉舊檔。就算寫到一半當機或斷電，舊的檔案也還是完整的。
// ============================================================================
bool WishlistStore::save()
{
    // 資料夾第一次可能還不存在，mkpath 會連中間的資料夾一起建立
    QDir().mkpath(QFileInfo(m_path).absolutePath());

    QJsonArray arr;
    for (const WishlistItem &item : m_items)
        arr.append(toJson(item));

    QJsonObject root;
    root["version"] = FILE_VERSION;
    root["items"]   = arr;

    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly)) {
        emit errorOccurred("無法儲存願望清單：" + file.errorString());
        return false;
    }
    // Indented：有縮排、換行，方便直接用記事本打開來看
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        emit errorOccurred("無法儲存願望清單：" + file.errorString());
        return false;
    }
    return true;
}

// ============================================================================
// 查詢
// ============================================================================
int WishlistStore::indexOf(const QString &gameID) const
{
    for (int i = 0; i < m_items.size(); ++i)
        if (m_items[i].gameID == gameID)
            return i;
    return -1;
}

const WishlistItem *WishlistStore::find(const QString &gameID) const
{
    const int i = indexOf(gameID);
    return i >= 0 ? &m_items[i] : nullptr;
}

QStringList WishlistStore::gameIDs() const
{
    QStringList ids;
    for (const WishlistItem &item : m_items)
        ids.append(item.gameID);
    return ids;
}

// ============================================================================
// 修改：改完立刻存檔，再通知
// ============================================================================
void WishlistStore::add(const Deal &deal)
{
    if (deal.gameID.isEmpty() || contains(deal.gameID))
        return;

    WishlistItem item;
    item.gameID         = deal.gameID;
    item.title          = deal.title;
    item.steamAppID     = deal.steamAppID;
    item.thumb          = deal.thumb;
    item.storeID        = deal.storeID;
    item.dealID         = deal.dealID;
    item.salePrice      = deal.salePrice;
    item.normalPrice    = deal.normalPrice;
    item.savings        = deal.savings;
    item.priceWhenAdded = deal.salePrice;
    item.addedAt        = QDateTime::currentDateTime();
    item.lastChecked    = item.addedAt;     // 剛從搜尋結果拿到的價格，算是最新的

    m_items.append(item);
    save();
    emit changed();
}

void WishlistStore::remove(const QString &gameID)
{
    const int i = indexOf(gameID);
    if (i < 0)
        return;
    m_items.removeAt(i);
    save();
    emit changed();
}

void WishlistStore::updatePrices(const QList<GamePrice> &prices)
{
    const QDateTime now = QDateTime::currentDateTime();
    bool updated = false;

    for (const GamePrice &p : prices) {
        const int i = indexOf(p.gameID);
        if (i < 0)
            continue;   // 查價期間被移除了

        WishlistItem &item = m_items[i];   // 參考：直接改清單裡的那一筆
        item.storeID     = p.storeID;
        item.dealID      = p.dealID;
        item.salePrice   = p.salePrice;
        item.normalPrice = p.normalPrice;
        item.savings     = p.savings;
        item.lowestEver  = p.lowestEver;
        item.lastChecked = now;
        // 名稱、圖片有給才更新，沒給就保留原本的
        if (!p.title.isEmpty())      item.title      = p.title;
        if (!p.thumb.isEmpty())      item.thumb      = p.thumb;
        if (!p.steamAppID.isEmpty()) item.steamAppID = p.steamAppID;
        updated = true;
    }

    if (updated) {
        save();
        emit changed();
    }
}
