// ============================================================================
// steamclient.h —— 和 Steam 商店溝通（不需要 API key）
//
// 用途：抓某款遊戲在 Steam 商店頁上的「預告片清單」，給 TrailerDialog 播放。
// 和另外兩個 client 一樣「完全不碰介面」，資料回來就 emit 訊號。
//
//   GET https://store.steampowered.com/api/appdetails?appids=1145360&filters=movies
//
// 注意：這是 Steam 商店網頁自己在用的端點，Valve 沒有正式文件，格式可能會變，
// 也有流量限制。所以只在使用者按下「觀看預告片」時才查，查過的會記起來。
// ============================================================================

#ifndef STEAMCLIENT_H
#define STEAMCLIENT_H

#include <QObject>
#include <QHash>
#include <QList>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;

// 一部預告片（對應回傳的 movies 陣列裡的一個物件）
struct Trailer
{
    QString name;       // "Hades - v1.0 Launch Trailer"
    QUrl    hlsUrl;     // HLS 串流網址（.m3u8），直接交給 QMediaPlayer 播放
};

class SteamClient : public QObject
{
    Q_OBJECT

public:
    explicit SteamClient(QObject *parent = nullptr);

    // 抓預告片清單 → 完成後 emit trailersReady（查過的會直接從快取 emit）
    void fetchTrailers(const QString &steamAppID);

    // Steam 商店頁網址，無法播放時的備案
    static QUrl storeUrl(const QString &steamAppID);

signals:
    // 訊號都會帶著 steamAppID，接收端用它判斷「這是不是我要的那款」
    void trailersReady(const QString &steamAppID, const QList<Trailer> &trailers);   // 空清單 = 沒有預告片
    void errorOccurred(const QString &steamAppID, const QString &message);

private:
    QNetworkAccessManager *m_manager;
    QHash<QString, QList<Trailer>> m_cache;   // Steam AppID → 預告片清單
};

#endif // STEAMCLIENT_H
