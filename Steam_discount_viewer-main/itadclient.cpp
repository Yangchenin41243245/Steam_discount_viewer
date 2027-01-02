// ============================================================================
// itadclient.cpp
//
// 寫法和 cheapsharkclient.cpp 一樣：組網址 → get() → connect finished → 解析 JSON → emit。
// 不同的地方：
//   1. 每個請求都要帶 API key（放在 HTTP 標頭 ITAD-API-Key，不放網址，
//      這樣 key 不會出現在錯誤訊息或紀錄裡）
//   2. 價格是物件 { "amount": 6.24, "currency": "USD" }，而且是真正的數字，不是字串
//   3. 要連續發兩個請求（lookup → history），第二個寫在第一個的 lambda 裡面
// ============================================================================

#include "itadclient.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>   // std::sort

static const char *ITAD_API_BASE = "https://api.isthereanydeal.com";
static const int   STEAM_SHOP_ID = 61;     // ITAD 給 Steam 的商店編號

// settings.json 的完整路徑（和 wishlist.json 放在同一個資料夾）
static QString settingsPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/settings.json";
}

// ============================================================================
// API key 的讀寫
// settings.json 長這樣：{ "itadApiKey": "ac9f..." }
// 之後有別的設定也可以放進同一個檔案，所以寫入時是「讀出來 → 改一個欄位 → 寫回去」
// ============================================================================
QString ItadClient::loadApiKey()
{
    QFile file(settingsPath());
    if (!file.open(QIODevice::ReadOnly))
        return QString();   // 檔案不存在 = 還沒設定過
    return QJsonDocument::fromJson(file.readAll()).object()["itadApiKey"].toString();
}

bool ItadClient::saveApiKey(const QString &key, QString *error)
{
    const QString path = settingsPath();
    QDir().mkpath(QFileInfo(path).absolutePath());

    QJsonObject root;
    QFile old(path);
    if (old.open(QIODevice::ReadOnly))
        root = QJsonDocument::fromJson(old.readAll()).object();   // 保留其他設定
    old.close();
    root["itadApiKey"] = key.trimmed();

    QSaveFile file(path);   // 和願望清單一樣用 QSaveFile，寫到一半當機也不會壞
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) *error = file.errorString();
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        if (error) *error = file.errorString();
        return false;
    }
    return true;
}

// ============================================================================
ItadClient::ItadClient(QObject *parent)
    : QObject(parent)
    , m_manager(new QNetworkAccessManager(this))
{
}

QNetworkRequest ItadClient::makeRequest(const QUrl &url) const
{
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, "Steam_discount_viewer/0.1 (Qt school project)");
    req.setRawHeader("ITAD-API-Key", m_apiKey.toUtf8());   // API key 放在標頭
    req.setTransferTimeout(15000);
    return req;
}

// 和 CheapSharkClient::checkReply 同一套邏輯，多了「API key 錯誤」的判斷
bool ItadClient::checkReply(QNetworkReply *reply, int requestId, const QString &what)
{
    if (reply->error() == QNetworkReply::OperationCanceledError)
        return false;

    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 429) {
        const QByteArray wait = reply->rawHeader("Retry-After");
        emit errorOccurred(requestId, what + "：請求太頻繁，請等 "
                           + (wait.isEmpty() ? QString("一下") : QString::fromLatin1(wait) + " 秒")
                           + "再試");
        return false;
    }
    if (status == 401 || status == 403) {
        emit errorOccurred(requestId, what + "失敗：API key 錯誤或沒有權限，請到「設定」重新輸入");
        return false;
    }
    if (reply->error() != QNetworkReply::NoError) {
        // ITAD 出錯時會回 { "status_code": 400, "reason_phrase": "..." }，有的話一起顯示
        const QString reason = QJsonDocument::fromJson(reply->readAll()).object()["reason_phrase"].toString();
        emit errorOccurred(requestId, what + "失敗：" + (reason.isEmpty() ? reply->errorString() : reason));
        return false;
    }
    return true;
}

// ============================================================================
// 第 1 步：Steam AppID → ITAD 遊戲 ID
// GET /games/lookup/v1?appid=1145360
// 回傳：{ "found": true, "game": { "id": "018d937f-...", "title": "Hades", ... } }
//   或：{ "found": false }
// ============================================================================
int ItadClient::fetchSteamHistory(const QString &steamAppID, const QDateTime &since, const QString &country)
{
    const int requestId = m_nextRequestId++;

    // 查過了：直接進第 2 步
    if (m_idCache.contains(steamAppID)) {
        const GameRef ref = m_idCache.value(steamAppID);
        requestHistory(requestId, ref.id, ref.title, since, country);
        return requestId;
    }

    QUrl url(QString(ITAD_API_BASE) + "/games/lookup/v1");
    QUrlQuery q;
    q.addQueryItem("appid", steamAppID);
    url.setQuery(q);

    QNetworkReply *reply = m_manager->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, requestId, steamAppID, since, country]() {
        reply->deleteLater();
        if (!checkReply(reply, requestId, "查詢遊戲"))
            return;

        const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
        if (!root["found"].toBool()) {
            emit errorOccurred(requestId, "IsThereAnyDeal 找不到這款遊戲（Steam AppID " + steamAppID + "）");
            return;
        }
        const QJsonObject game = root["game"].toObject();
        const GameRef ref { game["id"].toString(), game["title"].toString() };
        m_idCache.insert(steamAppID, ref);

        // 第 1 步完成，接著發第 2 步的請求
        requestHistory(requestId, ref.id, ref.title, since, country);
    });
    return requestId;
}

// ============================================================================
// 第 2 步：價格歷史
// GET /games/history/v2?id=<uuid>&country=US&shops=61&since=2025-12-16T00:00:00Z
//
// 注意：
//   - 不帶 since 的話，ITAD 只給最近 3 個月
//   - 回傳順序是「新的在前」，畫圖要由舊到新，所以最後要排序
// ============================================================================
void ItadClient::requestHistory(int requestId, const QString &itadID, const QString &title,
                                const QDateTime &since, const QString &country)
{
    QUrl url(QString(ITAD_API_BASE) + "/games/history/v2");
    QUrlQuery q;
    q.addQueryItem("id", itadID);
    q.addQueryItem("country", country);
    q.addQueryItem("shops", QString::number(STEAM_SHOP_ID));
    q.addQueryItem("since", since.toUTC().toString(Qt::ISODate));   // 例如 2025-12-16T00:00:00Z
    url.setQuery(q);

    QNetworkReply *reply = m_manager->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, requestId, title]() {
        reply->deleteLater();
        if (!checkReply(reply, requestId, "讀取價格歷史"))
            return;

        const QJsonArray arr = QJsonDocument::fromJson(reply->readAll()).array();
        QList<PricePoint> points;
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            PricePoint p;
            p.time = QDateTime::fromString(o["timestamp"].toString(), Qt::ISODate);  // 含時區也能解析
            p.shop = o["shop"].toObject()["name"].toString();

            // deal 是 null → 下架；isObject() 會是 false
            const QJsonValue deal = o["deal"];
            if (deal.isObject()) {
                const QJsonObject d     = deal.toObject();
                const QJsonObject price = d["price"].toObject();
                p.available = true;
                p.price     = price["amount"].toDouble();
                p.currency  = price["currency"].toString();
                p.regular   = d["regular"].toObject()["amount"].toDouble();
                p.cut       = d["cut"].toInt();
            }
            if (p.time.isValid())
                points.append(p);
        }

        // 由舊到新排序。lambda 當作「比較函式」：a 比 b 早就排前面
        std::sort(points.begin(), points.end(),
                  [](const PricePoint &a, const PricePoint &b) { return a.time < b.time; });

        emit historyReady(requestId, title, points);
    });
}
