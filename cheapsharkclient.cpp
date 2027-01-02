// ============================================================================
// cheapsharkclient.cpp
//
// 每個 fetchXxx() 函式都是同一邏輯：
//
//   ① 組出網址            QUrl url("https://...");
//   ② 送出 GET 請求       QNetworkReply *reply = m_manager->get(request);
//                         → 這行「馬上」就回傳了，資料還在路上
//   ③ 預約「回來之後」要做的事
//                         connect(reply, &QNetworkReply::finished, this, [...](){ ... });
//   ④ （等網路回應到了，Qt 的事件迴圈才會執行 ③ 的 lambda）
//      在 lambda 裡：檢查錯誤 → 讀出 JSON → 轉成 Deal → emit 訊號
//
// 為什麼不能寫成「送出請求後，在下一行等資料」？
// 因為網路可能要等好幾秒。如果在這裡傻等，main() 裡的 exec() 事件迴圈
// 就沒辦法處理滑鼠、重畫視窗，整個畫面會凍結（Windows 顯示「沒有回應」）。
// 用「訊號通知」的方式，等待期間畫面照常運作，這就叫「非同步」。
// ============================================================================

#include "cheapsharkclient.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrlQuery>

#include <QHash>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <memory>   // std::shared_ptr（fetchGames 的批次計數用）

// 所有 API 網址的共同開頭
static const char *API_BASE = "https://www.cheapshark.com/api/1.0";

// ----------------------------------------------------------------------------
// CheapShark 的怪癖：大部分數字是用「字串」回傳的，例如 "salePrice": "19.99"，
// 但 releaseDate 又是真的數字。這個小工具兩種都能轉成 double。
// static（放在函式前）表示這個函式只在這個 .cpp 裡用，別的檔案看不到。
// ----------------------------------------------------------------------------
static double toNumber(const QJsonValue &v)
{
    if (v.isDouble())               // 本來就是數字
        return v.toDouble();
    return v.toString().toDouble(); // 是字串，先取字串再轉（和 DialogExample 的 toInt 同概念）
}

// ----------------------------------------------------------------------------
// 建構函式
// new QNetworkAccessManager(this)：parent 設成 this，
// 所以 CheapSharkClient 被刪除時，manager 也會被自動刪除（Qt 物件樹）。
// ----------------------------------------------------------------------------
CheapSharkClient::CheapSharkClient(QObject *parent)
    : QObject(parent)
    , m_manager(new QNetworkAccessManager(this))
{
}

// ----------------------------------------------------------------------------
// 建立一個請求，並加上所有請求都要的共同設定
// ----------------------------------------------------------------------------
QNetworkRequest CheapSharkClient::makeRequest(const QUrl &url) const
{
    QNetworkRequest req(url);
    // User-Agent：告訴對方「我是誰」。有些網站沒帶這個會拒絕服務。
    req.setHeader(QNetworkRequest::UserAgentHeader, "Steam_discount_viewer/0.1 (Qt school project)");
    // 15 秒都沒有資料傳過來，就當作失敗，不要永遠等下去
    req.setTransferTimeout(15000);
    return req;
}

// ----------------------------------------------------------------------------
// 共用的錯誤檢查
// what 是給人看的「正在做什麼」，例如 "搜尋優惠"，錯誤訊息會變成「搜尋優惠失敗：...」
// ----------------------------------------------------------------------------
bool CheapSharkClient::checkReply(QNetworkReply *reply, const QString &what)
{
    // 情況 1：是我們自己呼叫 abort() 取消的（見 fetchDeals），不算錯誤，安靜離開
    if (reply->error() == QNetworkReply::OperationCanceledError)
        return false;

    // 情況 2：HTTP 狀態碼 429 = Too Many Requests（請求太頻繁，被暫時封鎖）
    // 伺服器會在 Retry-After 標頭告訴我們要等幾秒
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 429) {
        const QByteArray wait = reply->rawHeader("Retry-After");
        emit errorOccurred(what + "：請求太頻繁，請等 "
                           + (wait.isEmpty() ? QString("一下") : QString::fromLatin1(wait) + " 秒")
                           + "再試");
        return false;
    }

    // 情況 3：其他網路錯誤（沒網路、找不到主機、逾時、404……）
    // errorString() 是 Qt 幫我們準備好的錯誤說明
    if (reply->error() != QNetworkReply::NoError) {
        emit errorOccurred(what + "失敗：" + reply->errorString());
        return false;
    }
    return true;   // 一切正常
}

// ----------------------------------------------------------------------------
// 產生「前往商店」的轉址連結
// 使用者點下去會先到 CheapShark，再被轉到真正的商店頁面。
// ----------------------------------------------------------------------------
QUrl CheapSharkClient::redirectUrl(const QString &dealID)
{
    // dealID 本身已經是 URL 編碼過的（例如含 %2B，代表 +），直接接上去，不要再編碼一次
    // （再編碼一次 % 會變成 %25，網址就錯了）
    return QUrl("https://www.cheapshark.com/redirect?dealID=" + dealID);
}

// ============================================================================
// GET /stores —— 抓商店清單
// 回傳範例：[ {"storeID":"1","storeName":"Steam","isActive":1, ...}, ... ]
// ============================================================================
void CheapSharkClient::fetchStores()
{
    // ① + ② 組網址並送出請求
    QNetworkReply *reply = m_manager->get(makeRequest(QUrl(QString(API_BASE) + "/stores")));

    // ③ 預約：等 reply 發出 finished 訊號時，執行下面這段 lambda
    //
    // lambda 是「沒有名字的小函式」，可以直接寫在 connect 裡，不用另外宣告一個槽。
    //   [this, reply]  ← 捕獲清單：lambda 裡要用到外面的哪些變數
    //   ()             ← 參數（finished 訊號沒有參數）
    //   { ... }        ← 函式內容
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        // reply 是 manager 幫我們 new 出來的，用完要釋放。
        // deleteLater() = 「等這段程式跑完、回到事件迴圈後再刪」，
        // 所以下面還能繼續用 reply，很安全。寫在最前面就不會忘記。
        reply->deleteLater();

        if (!checkReply(reply, "讀取商店清單"))
            return;

        // ④ 解析 JSON
        // readAll() 取出伺服器回傳的原始文字 → fromJson 解析 → .array() 因為最外層是 [ ]
        const QJsonArray arr = QJsonDocument::fromJson(reply->readAll()).array();
        QList<StoreInfo> stores;
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();     // 陣列裡每個元素是 { }
            StoreInfo s;
            s.id = o["storeID"].toString();          // o["欄位名"] 取值
            s.name = o["storeName"].toString();
            s.active = toNumber(o["isActive"]) != 0;
            stores.append(s);
        }
        // 通知主視窗：資料好了
        emit storesReady(stores);
    });
}

// ============================================================================
// GET /deals?... —— 依條件搜尋優惠
// ============================================================================
void CheapSharkClient::fetchDeals(const DealQuery &query)
{
    // 使用者連按兩次搜尋、或快速按下一頁時，舊的請求可能還沒回來。
    // 如果不取消，舊結果可能「比新結果晚到」，把畫面蓋成舊資料。
    // abort() 後舊 reply 也會發 finished，但錯誤碼是 OperationCanceledError，
    // checkReply 會把它忽略掉。
    if (m_dealsReply)
        m_dealsReply->abort();

    // 用 QUrlQuery 組網址參數，它會自動處理特殊字元（空白、&、中文……）
    // 最後網址會長得像：/deals?pageNumber=0&pageSize=30&sortBy=DealRating&storeID=1&onSale=1
    QUrlQuery q;
    q.addQueryItem("pageNumber", QString::number(query.pageNumber));
    q.addQueryItem("pageSize", QString::number(query.pageSize));
    q.addQueryItem("sortBy", query.sortBy);
    q.addQueryItem("desc", query.desc ? "1" : "0");
    // 下面這些是「有設定才加」，沒設定就不送，API 會當作不限
    // 名稱是使用者自由輸入的：QUrlQuery 不會編碼「+」，伺服器會把它當成空白，
    // 所以先用 toPercentEncoding 把特殊字元都編碼好（+ → %2B）
    if (!query.title.isEmpty())
        q.addQueryItem("title", QString::fromLatin1(QUrl::toPercentEncoding(query.title)));
    if (!query.storeID.isEmpty()) q.addQueryItem("storeID", query.storeID);
    if (query.upperPrice > 0)     q.addQueryItem("upperPrice", QString::number(query.upperPrice));
    if (query.minSteamRating > 0) q.addQueryItem("steamRating", QString::number(query.minSteamRating));
    if (query.minMetacritic > 0)  q.addQueryItem("metacritic", QString::number(query.minMetacritic));
    if (query.onSaleOnly)         q.addQueryItem("onSale", "1");

    QUrl url(QString(API_BASE) + "/deals");
    url.setQuery(q);

    QNetworkReply *reply = m_manager->get(makeRequest(url));
    m_dealsReply = reply;   // 記住它，下次搜尋時才能取消

    // page 先存成區域變數再放進捕獲清單：
    // lambda 是「之後」才執行的，那時 query 這個參數早就不存在了，
    // 所以要把需要的值「複製」一份帶進去。
    const int page = query.pageNumber;

    connect(reply, &QNetworkReply::finished, this, [this, reply, page]() {
        reply->deleteLater();
        if (!checkReply(reply, "搜尋優惠"))
            return;

        // 總頁數不在 JSON 裡，而是放在「回應標頭」(HTTP header)。
        // 注意：X-Total-Page-Count 是「最後一頁的編號」（從 0 算），
        // 例如值是 4，代表有第 0~4 頁，共 5 頁，所以要 +1。
        int totalPages = 0;
        if (reply->hasRawHeader("X-Total-Page-Count"))
            totalPages = reply->rawHeader("X-Total-Page-Count").toInt() + 1;

        // JSON → QList<Deal>，一個欄位一個欄位搬過去
        const QJsonArray arr = QJsonDocument::fromJson(reply->readAll()).array();
        QList<Deal> deals;
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            Deal d;
            d.dealID             = o["dealID"].toString();
            d.title              = o["title"].toString();
            d.storeID            = o["storeID"].toString();
            d.gameID             = o["gameID"].toString();
            d.steamAppID         = o["steamAppID"].toString();
            d.thumb              = o["thumb"].toString();
            d.steamRatingText    = o["steamRatingText"].toString();
            d.salePrice          = toNumber(o["salePrice"]);       // "19.99" → 19.99
            d.normalPrice        = toNumber(o["normalPrice"]);
            d.savings            = toNumber(o["savings"]);
            d.metacriticScore    = int(toNumber(o["metacriticScore"]));
            d.steamRatingPercent = int(toNumber(o["steamRatingPercent"]));
            d.steamRatingCount   = int(toNumber(o["steamRatingCount"]));
            d.releaseDate        = qint64(toNumber(o["releaseDate"]));
            deals.append(d);
        }

        if (totalPages <= 0)   // 萬一標頭沒給，至少算有「目前這一頁」
            totalPages = page + 1;

        emit dealsReady(deals, page, totalPages);
    });
}

// ============================================================================
// 下載縮圖 —— 和上面一樣，只是回來的不是 JSON，而是圖片的二進位資料
// ============================================================================
void CheapSharkClient::fetchImage(const QString &url)
{
    QNetworkReply *reply = m_manager->get(makeRequest(QUrl(url)));

    // 這裡把 url 也帶進 lambda，emit 時一起送出，
    // 主視窗才知道「這張圖是哪一筆遊戲的」
    connect(reply, &QNetworkReply::finished, this, [this, reply, url]() {
        reply->deleteLater();
        // 圖片失敗不重要，不跳錯誤訊息，只通知主視窗把「載入中…」換掉
        if (reply->error() != QNetworkReply::NoError) {
            emit imageFailed(url);
            return;
        }

        // loadFromData：把下載到的 bytes（jpg/png）解碼成可以顯示的 QPixmap
        QPixmap pix;
        if (pix.loadFromData(reply->readAll()))
            emit imageReady(url, pix);
        else
            emit imageFailed(url);   // 下載成功，但內容不是看得懂的圖片
    });
}

// ============================================================================
// GET /games?ids=128,612,... —— 一次查多款遊戲目前的價格（願望清單用）
//
// API 規定一次最多 25 個 id，所以超過時要拆成好幾個請求（批次）。
// 每個批次各自回來，全部回來之後才 emit 一次 gamesReady，
// 主視窗就不用管「拆了幾批」。
//
// 回傳範例（注意最外層是 { }，名稱就是 gameID）：
//   { "128": { "info": { "title": "BioShock", "steamAppID": "7670", "thumb": "..." },
//              "cheapestPriceEver": { "price": "3.50", "date": 1792743769 },
//              "deals": [ { "storeID": "27", "dealID": "...", "price": "3.92",
//                           "retailPrice": "19.99", "savings": "80.39" }, ... ] } }
// ============================================================================
void CheapSharkClient::fetchGames(const QStringList &gameIDs)
{
    if (gameIDs.isEmpty()) {
        emit gamesReady({});
        return;
    }

    // 所有批次共用的「進度」：還剩幾批沒回來、已經收到的結果。
    // 用 shared_ptr 包起來，每個 lambda 各複製一份指標，指到同一份資料；
    // 最後一個 lambda 結束後，這份資料會自動釋放。
    struct Progress {
        int remaining = 0;
        QList<GamePrice> results;
    };
    auto progress = std::make_shared<Progress>();

    const int batchSize = 25;
    progress->remaining = (gameIDs.size() + batchSize - 1) / batchSize;   // 無條件進位

    for (int start = 0; start < gameIDs.size(); start += batchSize) {
        // mid(起點, 長度)：取出這一批的 id，再用逗號接起來
        const QStringList batch = gameIDs.mid(start, batchSize);
        QUrlQuery q;
        q.addQueryItem("ids", batch.join(','));
        QUrl url(QString(API_BASE) + "/games");
        url.setQuery(q);

        QNetworkReply *reply = m_manager->get(makeRequest(url));
        connect(reply, &QNetworkReply::finished, this, [this, reply, progress]() {
            reply->deleteLater();

            if (checkReply(reply, "更新願望清單價格")) {
                // 最外層是 { }，所以用 .object()；再一個一個名稱（gameID）看
                const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
                for (auto it = root.begin(); it != root.end(); ++it) {
                    const QJsonObject game = it.value().toObject();
                    const QJsonObject info = game["info"].toObject();

                    GamePrice p;
                    p.gameID     = it.key();                         // 名稱本身就是 gameID
                    p.title      = info["title"].toString();
                    p.steamAppID = info["steamAppID"].toString();    // 可能是 null → 空字串
                    p.thumb      = info["thumb"].toString();
                    p.lowestEver = toNumber(game["cheapestPriceEver"].toObject()["price"]);

                    // 在所有商店裡找最便宜的一家（不假設 API 已經排好序）
                    const QJsonArray deals = game["deals"].toArray();
                    bool found = false;
                    for (const QJsonValue &v : deals) {
                        const QJsonObject d = v.toObject();
                        const double price = toNumber(d["price"]);
                        if (!found || price < p.salePrice) {
                            found         = true;
                            p.salePrice   = price;
                            p.normalPrice = toNumber(d["retailPrice"]);
                            p.savings     = toNumber(d["savings"]);
                            p.storeID     = d["storeID"].toString();
                            p.dealID      = d["dealID"].toString();
                        }
                    }
                    if (found)   // 沒有任何商店在賣，就不回報（保留舊資料）
                        progress->results.append(p);
                }
            }

            // 不管成功或失敗，這一批都算「回來了」
            if (--progress->remaining == 0)
                emit gamesReady(progress->results);
        });
    }
}

// ============================================================================
// 各平台比價：沿用願望清單的 /games?ids= 查詢，但保留所有商店的報價。
// ============================================================================
static bool readOfferNumber(const QJsonValue &value, double &number)
{
    bool ok = false;
    if (value.isDouble()) {
        number = value.toDouble();
        ok = true;
    } else if (value.isString()) {
        number = value.toString().toDouble(&ok);
    }
    return ok && std::isfinite(number);
}

bool CheapSharkClient::parseComparison(const QByteArray &json, const QString &gameID,
                                       GameComparison &result, QString &error)
{
    result = GameComparison();
    error.clear();
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        error = "伺服器回傳的比價資料格式錯誤。";
        return false;
    }

    const QJsonValue game = doc.object().value(gameID);
    if (!game.isObject()) {
        error = "找不到這款遊戲的比價資料。";
        return false;
    }

    const QJsonObject obj = game.toObject();
    const QJsonValue deals = obj.value("deals");
    if (!deals.isArray()) {
        error = "伺服器未提供有效的商店報價清單。";
        return false;
    }

    // 不能把缺少或無效的 price 當成 0（免費），否則會錯誤標記最低價。
    QHash<QString, StoreOffer> byStore;
    for (const QJsonValue &value : deals.toArray()) {
        const QJsonObject d = value.toObject();
        StoreOffer offer;
        offer.storeID = d.value("storeID").toString().trimmed();
        offer.dealID = d.value("dealID").toString();
        if (offer.storeID.isEmpty() || offer.dealID.isEmpty()
            || !readOfferNumber(d.value("price"), offer.salePrice)
            || !readOfferNumber(d.value("retailPrice"), offer.normalPrice)
            || offer.salePrice < 0 || offer.normalPrice < 0
            || !readOfferNumber(d.value("savings"), offer.savings)
            || offer.savings < 0 || offer.savings > 100) {
            error = "商店報價包含無效資料，暫時無法可靠比較。請稍後重試。";
            return false;
        }

        // 若 API 同一商店回傳多筆報價，只保留其中價格最低的一筆。
        const auto previous = byStore.constFind(offer.storeID);
        if (previous == byStore.constEnd() || offer.salePrice < previous.value().salePrice)
            byStore.insert(offer.storeID, offer);
    }
    result.title = obj.value("info").toObject().value("title").toString();
    result.offers = byStore.values();
    std::sort(result.offers.begin(), result.offers.end(),
              [](const StoreOffer &a, const StoreOffer &b) {
        if (a.salePrice != b.salePrice)
            return a.salePrice < b.salePrice;
        return a.storeID < b.storeID;
    });
    return true;
}

int CheapSharkClient::fetchComparison(const QString &gameID)
{
    const int requestId = m_nextComparisonId++;
    if (gameID.isEmpty()) {
        QTimer::singleShot(0, this, [this, requestId]() {
            emit comparisonFailed(requestId, "缺少遊戲編號，無法比價。");
        });
        return requestId;
    }

    QUrl url(QString(API_BASE) + "/games");
    QUrlQuery query;
    query.addQueryItem("ids", gameID);
    url.setQuery(query);
    QNetworkReply *reply = m_manager->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, requestId, gameID]() {
        reply->deleteLater();
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 429) {
            const QString wait = QString::fromLatin1(reply->rawHeader("Retry-After"));
            emit comparisonFailed(requestId, wait.isEmpty()
                ? QString("請求太頻繁，請稍後再試。")
                : QString("請求太頻繁，請等待 %1 秒再試。").arg(wait));
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            emit comparisonFailed(requestId, "讀取比價失敗：" + reply->errorString());
            return;
        }
        GameComparison result;
        QString error;
        if (parseComparison(reply->readAll(), gameID, result, error))
            emit comparisonReady(requestId, result);
        else
            emit comparisonFailed(requestId, error);
    });
    return requestId;
}
