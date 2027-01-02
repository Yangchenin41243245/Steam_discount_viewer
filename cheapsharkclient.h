// ============================================================================
// cheapsharkclient.h
//
// 宣告「和 CheapShark 網站溝通」需要的所有東西：
//   1. 三個資料結構 Deal / StoreInfo / DealQuery —— 用來裝資料
//   2. CheapSharkClient 類別 —— 負責發出網路請求、把 JSON 轉成 Deal
//
// 這個類別「完全不碰介面」。它只負責拿資料，拿到後用「訊號」通知別人；要怎麼顯示是主視窗 (Steam_viewer) 的事。
// 好處是之後要加 Steam API 或換介面，都不用改到這裡。
// ============================================================================

#ifndef CHEAPSHARKCLIENT_H
#define CHEAPSHARKCLIENT_H

#include <QObject>
#include <QByteArray>
#include <QList>
#include <QPixmap>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QUrl>

// 前置宣告（和 Hellogui 的 class QPushButton; 同一招）：
// .h 裡只用到這些類別的「指標」或「參考」，不需要完整定義，
// 真正要用到它們的函式時，才在 .cpp 裡 #include。這樣可以加快編譯。
class QNetworkAccessManager;
class QNetworkReply;
class QNetworkRequest;

// ----------------------------------------------------------------------------
// Deal：一筆打折資料
// CheapShark 的 /deals 會回傳一個 JSON 陣列，陣列裡每個物件長這樣：
//   { "title": "Hades", "salePrice": "12.49", "savings": "50.02", ... }
// 我們把每個 JSON 物件轉成一個 Deal，之後程式裡就用 d.title、d.salePrice
// 這種寫法取值，比每次都去翻 JSON 方便、也不容易打錯欄位名稱。
// ----------------------------------------------------------------------------
struct Deal
{
    QString dealID;             // 這筆優惠的代號，產生「前往商店」連結時要用
    QString title;              // 遊戲名稱
    QString storeID;            // 哪一家商店（"1" = Steam），對照 StoreInfo 換成名字
    QString gameID;             // CheapShark 內部的遊戲代號
    QString steamAppID;         // Steam 的遊戲編號，之後串 Steam API 會用到
    QString thumb;              // 縮圖網址
    QString steamRatingText;    // Steam 評價文字，例如 "Very Positive"
    double  salePrice = 0;      // 特價（美元）
    double  normalPrice = 0;    // 原價（美元）
    double  savings = 0;        // 折扣百分比 0~100，例如 75.3 代表打 25 折左右
    int     metacriticScore = 0;    // Metacritic 分數，0 = 沒有資料
    int     steamRatingPercent = 0; // Steam 好評率 %
    int     steamRatingCount = 0;   // Steam 評論數，0 = 沒有資料
    qint64  releaseDate = 0;    // 發行日期，Unix 時間（從 1970/1/1 起算的秒數）
};

// StoreInfo：一家商店（對應 /stores 回傳的每個物件）
struct StoreInfo
{
    QString id;                 // "1"
    QString name;               // "Steam"
    bool    active = true;      // 商店是否還在營運（關掉的不放進下拉選單）
};

// ----------------------------------------------------------------------------
// GamePrice：一款遊戲「目前」的價格（給願望清單更新價格用）
// 來源是 /games?ids=128,612，回傳的最外層是 { }，用 gameID 當名稱：
//   { "128": { "info": {...}, "cheapestPriceEver": {...}, "deals": [ {...}, ... ] },
//     "612": { ... } }
// deals 是「各家商店的價格」，我們只取最便宜的那一家。
// ----------------------------------------------------------------------------
struct GamePrice
{
    QString gameID;
    QString title;
    QString steamAppID;
    QString thumb;
    QString storeID;            // 目前最便宜的商店
    QString dealID;             // 那家商店的優惠代號（前往商店用）
    double  salePrice = 0;      // 目前最低價
    double  normalPrice = 0;    // 那家商店的原價
    double  savings = 0;        // 折扣百分比
    double  lowestEver = 0;     // 歷史最低價，0 = 沒有資料
};

// ----------------------------------------------------------------------------
// DealQuery：搜尋條件
// 主視窗把畫面上使用者選的條件填進這個 struct，再交給 fetchDeals()。
// 每個欄位最後都會變成網址後面的一個參數，例如
//   https://www.cheapshark.com/api/1.0/deals?storeID=1&upperPrice=15&onSale=1
// 預設值寫在後面（= 0、= true），沒設定的就用預設。
// ----------------------------------------------------------------------------
// 同一款遊戲在某一家商店的即時報價（美元）。
struct StoreOffer
{
    QString storeID;
    QString dealID;
    double salePrice = 0;
    double normalPrice = 0;
    double savings = 0;
};

struct GameComparison
{
    QString title;
    QList<StoreOffer> offers; // 每家商店一筆，依售價由低至高
};

struct DealQuery
{
    QString title;              // 空字串 = 不限
    QString storeID;            // 空字串 = 全部商店
    int     upperPrice = 0;     // 0 = 不限（API 規定 50 以上也視為不限）
    int     minSteamRating = 0; // 0 = 不限
    int     minMetacritic = 0;  // 0 = 不限
    QString sortBy = "DealRating";  // 排序方式，值必須是 API 認得的英文字
    bool    desc = false;       // 反向排序
    bool    onSaleOnly = true;  // 只要特價中的
    int     pageNumber = 0;     // 第幾頁，從 0 開始算
    int     pageSize = 30;      // 一頁幾筆，CheapShark 上限 60
};

// ----------------------------------------------------------------------------
// CheapSharkClient
//
// 繼承 QObject 並加上 Q_OBJECT，才能有自己的 signals（moc 會幫忙產生程式碼，
// 和你在 BuiltinDialog 學到的一樣）。
//
// 使用方式（在主視窗裡）：
//   1. connect 它的訊號到自己的槽
//   2. 呼叫 fetchDeals(...)
//   3. 函式會「馬上」回傳，資料還沒回來；等網路回應到了，
//      它會 emit dealsReady(...)，主視窗的槽就會被呼叫
// ----------------------------------------------------------------------------
class CheapSharkClient : public QObject
{
    Q_OBJECT

public:
    explicit CheapSharkClient(QObject *parent = nullptr);

    void fetchStores();                         // 抓商店清單 → 完成後 emit storesReady
    void fetchDeals(const DealQuery &query);    // 搜尋優惠   → 完成後 emit dealsReady
    void fetchImage(const QString &url);        // 下載縮圖   → 完成後 emit imageReady
    void fetchGames(const QStringList &gameIDs);// 查多款遊戲目前價格 → 全部完成後 emit gamesReady

    int fetchComparison(const QString &gameID); // 每次回傳獨立請求編號
    // 獨立解析函式，方便用固定 JSON 測試，不必連網。
    static bool parseComparison(const QByteArray &json, const QString &gameID,
                                GameComparison &result, QString &error);

    // CheapShark 免費使用的條件：把使用者導去商店時，要經過它的轉址連結。
    // static：不需要物件就能呼叫，寫法是 CheapSharkClient::redirectUrl(id)
    static QUrl redirectUrl(const QString &dealID);

signals:
    // 訊號只要宣告、不用寫內容（moc 會產生）。emit 時把資料一起帶出去。
    void storesReady(const QList<StoreInfo> &stores);
    void dealsReady(const QList<Deal> &deals, int pageNumber, int totalPages);
    void imageReady(const QString &url, const QPixmap &pixmap);
    void imageFailed(const QString &url);              // 縮圖下載或解碼失敗
    void gamesReady(const QList<GamePrice> &prices);   // 失敗的批次不會出現在 prices 裡
    void comparisonReady(int requestId, const GameComparison &result);
    void comparisonFailed(int requestId, const QString &message);
    void errorOccurred(const QString &message);

private:
    // 幫每個請求加上共同設定（User-Agent、逾時）
    QNetworkRequest makeRequest(const QUrl &url) const;
    // 共用的錯誤檢查：沒問題回傳 true；有問題就 emit errorOccurred 並回傳 false
    bool checkReply(QNetworkReply *reply, const QString &what);

    // 真正負責上網的物件。整個程式共用一個就好（Qt 官方也建議這樣做）。
    QNetworkAccessManager *m_manager;

    // 目前「進行中」的搜尋請求。
    // QPointer 是一種「聰明指標」：它指的物件被刪掉時，會自動變成 nullptr，
    // 所以 if (m_dealsReply) 可以安全判斷「它還在不在」，不會指到已刪除的記憶體。
    QPointer<QNetworkReply> m_dealsReply;
    int m_nextComparisonId = 1;
};

#endif // CHEAPSHARKCLIENT_H
