// ============================================================================
// itadclient.h —— 和 IsThereAnyDeal (ITAD) API 溝通
//
// 用途：抓某款遊戲在 Steam 上的「價格歷史」，給 PriceHistoryDialog 畫圖。
// 和 CheapSharkClient 一樣「完全不碰介面」，資料回來就 emit 訊號。
//
// 抓價格歷史要兩步（兩個請求）：
//   1. GET /games/lookup/v1?appid=1145360
//      → 用 Steam AppID 換成 ITAD 自己的遊戲 ID（一串 uuid）
//   2. GET /games/history/v2?id=<uuid>&country=US&shops=61&since=...
//      → 拿到「每一次價格變動」的紀錄
// fetchSteamHistory() 會自動做完這兩步，第 1 步的結果會記起來，下次不用再查。
//
// ITAD 需要 API key（到 https://isthereanydeal.com/apps/my/ 申請）。
// key 不寫在程式碼裡（否則一 commit 就公開了），而是存在
//   C:\Users\<使用者>\AppData\Roaming\Steam_discount_viewer\settings.json
// ============================================================================

#ifndef ITADCLIENT_H
#define ITADCLIENT_H

#include <QObject>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>

class QNetworkAccessManager;
class QNetworkReply;
class QNetworkRequest;
class QUrl;

// ----------------------------------------------------------------------------
// PricePoint：一筆價格變動紀錄（對應 /games/history/v2 回傳陣列裡的一個物件）
//   { "timestamp": "2026-11-24T19:17:46+01:00",
//     "shop": { "id": 61, "name": "Steam" },
//     "deal": { "price":   { "amount": 6.24,  "currency": "USD" },
//               "regular": { "amount": 24.99, "currency": "USD" },
//               "cut": 75 } }
// 意思是：「從這個時間點開始，價格變成 6.24」，一直維持到下一筆紀錄。
// deal 可能是 null，代表商店從這個時間點開始不賣了（available = false）。
// ----------------------------------------------------------------------------
struct PricePoint
{
    QDateTime time;
    QString   shop;
    bool      available = false;    // false = deal 是 null（下架）
    double    price = 0;            // 售價
    double    regular = 0;          // 原價
    int       cut = 0;              // 折扣 %
    QString   currency;             // "USD"
};

class ItadClient : public QObject
{
    Q_OBJECT

public:
    explicit ItadClient(QObject *parent = nullptr);

    void    setApiKey(const QString &key) { m_apiKey = key.trimmed(); }
    QString apiKey() const { return m_apiKey; }
    bool    hasApiKey() const { return !m_apiKey.isEmpty(); }

    // 從 AppData 的 settings.json 讀 / 寫 API key（static：不需要物件就能呼叫）
    static QString loadApiKey();
    static bool    saveApiKey(const QString &key, QString *error = nullptr);

    // 抓 Steam 上的價格歷史。回傳「請求編號」，結果的訊號會帶同一個編號，
    // 呼叫端用它判斷「這是不是我最後一次要的」（使用者可能連續切換時間範圍）。
    int fetchSteamHistory(const QString &steamAppID, const QDateTime &since,
                          const QString &country = "US");

signals:
    void historyReady(int requestId, const QString &title, const QList<PricePoint> &points);
    void errorOccurred(int requestId, const QString &message);

private:
    QNetworkRequest makeRequest(const QUrl &url) const;
    bool checkReply(QNetworkReply *reply, int requestId, const QString &what);
    void requestHistory(int requestId, const QString &itadID, const QString &title,
                        const QDateTime &since, const QString &country);

    QNetworkAccessManager *m_manager;
    QString m_apiKey;
    int     m_nextRequestId = 1;

    // 快取：Steam AppID → (ITAD 遊戲 ID, 遊戲名稱)，同一款遊戲不用重複 lookup
    struct GameRef { QString id; QString title; };
    QHash<QString, GameRef> m_idCache;
};

#endif // ITADCLIENT_H
