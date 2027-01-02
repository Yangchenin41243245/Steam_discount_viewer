// ============================================================================
// steamclient.cpp
//
// 寫法和 cheapsharkclient.cpp 一樣：組網址 → get() → connect finished → 解析 JSON → emit。
//
// 回傳範例（最外層是 { }，名稱就是 AppID）：
//   { "1145360": { "success": true,
//                  "data": { "movies": [ { "name": "Hades - v1.0 Launch Trailer",
//                                          "hls_h264":  "https://.../hls_264_master.m3u8",
//                                          "dash_h264": "https://.../dash_h264.mpd", ... } ] } } }
// 同一部影片有 HLS 和 DASH 兩種串流格式，Qt 內建的播放後端打不開 DASH，所以只用 HLS。
// ============================================================================

#include "steamclient.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrlQuery>

SteamClient::SteamClient(QObject *parent)
    : QObject(parent)
    , m_manager(new QNetworkAccessManager(this))
{
}

QUrl SteamClient::storeUrl(const QString &steamAppID)
{
    return QUrl("https://store.steampowered.com/app/" + steamAppID);
}

void SteamClient::fetchTrailers(const QString &steamAppID)
{
    if (m_cache.contains(steamAppID)) {
        emit trailersReady(steamAppID, m_cache.value(steamAppID));
        return;
    }

    QUrl url("https://store.steampowered.com/api/appdetails");
    QUrlQuery q;
    q.addQueryItem("appids", steamAppID);
    q.addQueryItem("filters", "movies");   // 只要影片，不用把整頁商店資料都抓回來
    url.setQuery(q);

    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, "Steam_discount_viewer/0.1 (Qt school project)");
    req.setTransferTimeout(15000);

    QNetworkReply *reply = m_manager->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, steamAppID]() {
        reply->deleteLater();

        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 429 || status == 403) {
            emit errorOccurred(steamAppID, "Steam 請求太頻繁，請過幾分鐘再試");
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            emit errorOccurred(steamAppID, "讀取預告片失敗：" + reply->errorString());
            return;
        }

        const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
        if (!root.contains(steamAppID)) {   // 流量超過時，Steam 也可能只回傳 null
            emit errorOccurred(steamAppID, "讀取預告片失敗：Steam 回傳的資料無法辨識");
            return;
        }
        const QJsonObject app = root[steamAppID].toObject();
        if (!app["success"].toBool()) {
            emit errorOccurred(steamAppID, "Steam 沒有提供這款遊戲的資料（可能已下架或有地區限制）");
            return;
        }

        // 沒有影片時 data 會是空陣列 [ ]，toObject() 會得到空物件，movies 自然也是空的
        const QJsonArray movies = app["data"].toObject()["movies"].toArray();
        QList<Trailer> trailers;
        for (const QJsonValue &v : movies) {
            const QJsonObject o = v.toObject();
            const Trailer t { o["name"].toString(), QUrl(o["hls_h264"].toString()) };
            if (!t.hlsUrl.isEmpty())
                trailers.append(t);
        }
        m_cache.insert(steamAppID, trailers);
        emit trailersReady(steamAppID, trailers);
    });
}
