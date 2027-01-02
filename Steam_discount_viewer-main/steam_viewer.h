// ============================================================================
// steam_viewer.h —— 主視窗
//
// 主視窗只做兩個工作：
//   1. 畫出介面、讀取使用者輸入的搜尋條件
//   2. 接收 CheapSharkClient 送來的資料，填進表格和右側面板
// 網路相關的事全部交給 m_client（CheapSharkClient）。
// ============================================================================

#ifndef STEAM_VIEWER_H
#define STEAM_VIEWER_H

#include <QMainWindow>
#include <QHash>
#include <QList>
#include <QPixmap>
#include <QPointer>
#include "cheapsharkclient.h"   // 要用到 Deal、StoreInfo 的完整定義，所以要 include
#include "wishlist.h"           // 願望清單（WishlistStore、WishlistItem）
#include "itadclient.h"         // IsThereAnyDeal（價格歷史）
#include "steamclient.h"        // Steam 商店（預告片）

// 前置宣告：這些元件在 .h 裡只用到指標，真正的 #include 放在 .cpp（用 <QtWidgets> 一次引入）
class QLineEdit;
class QComboBox;
class QSpinBox;
class QCheckBox;
class QPushButton;
class QTableWidget;
class QLabel;
class QTabWidget;
class TrailerDialog;

// QMainWindow 比 QWidget / QDialog 多了「狀態列 statusBar()」、選單列、工具列，
// 而且中間要用 setCentralWidget() 放一個主要元件。
class Steam_viewer : public QMainWindow
{
    Q_OBJECT

public:
    explicit Steam_viewer(QWidget *parent = nullptr);
    ~Steam_viewer() override;

private slots:
    // ---- 使用者操作觸發的槽 ----
    void onSearchTriggered();       // 按「搜尋」或在名稱欄按 Enter：切到「搜尋結果」分頁再搜尋
    void startNewSearch();          // 從第 1 頁開始搜尋（程式啟動時也會自動呼叫）
    void prevPage();                // 上一頁
    void nextPage();                // 下一頁
    void refreshDetail();           // 選到別的列 / 切換分頁 → 更新右側詳情
    void openCurrentDeal();         // 雙擊列 / 按「前往商店頁面」→ 開瀏覽器
    void toggleWishlist();          // 按「加入 / 移除願望清單」
    void refreshWishlistPrices();   // 按「更新價格」（啟動時也會自動做一次）
    void openPriceComparison();     // 按「各平台比價」→ 查詢同款遊戲所有商店
    void openPriceHistory();        // 按「價格歷史」→ 開圖表視窗
    void openTrailer();             // 按「觀看預告片」→ 開播放器視窗
    bool askApiKey();               // 選單「設定 → IsThereAnyDeal API Key」；有輸入 key 回傳 true

    // ---- CheapSharkClient 的訊號觸發的槽（資料回來了）----
    void onStoresReady(const QList<StoreInfo> &stores);
    void onDealsReady(const QList<Deal> &deals, int pageNumber, int totalPages);
    void onImageReady(const QString &url, const QPixmap &pixmap);
    void onImageFailed(const QString &url);
    void onGamesReady(const QList<GamePrice> &prices);
    void onError(const QString &message);

    // ---- WishlistStore 的訊號 ----
    void onWishlistChanged();

private:
    // ---- 一般成員函式（不是槽，只在類別內部呼叫）----
    void setupUi();                 // 建立所有元件和版面（建構函式太長，拆出來）
    void requestPage(int page);     // 讀取畫面上的條件，請 client 去抓第 page 頁
    void showDetail(int dealIndex); // 在右側顯示 m_deals[dealIndex]
    void showWishDetail(const WishlistItem &item);   // 在右側顯示願望清單的一筆
    void showThumb(const QString &url);              // 右側縮圖：快取有就用，沒有就下載
    void updateWishButton();        // 依「目前這款在不在清單裡」切換按鈕文字
    void updateSteamButtons();      // 有 Steam AppID 才能按「價格歷史」「觀看預告片」
    void fillWishTable();           // 把 m_wishlist 的資料填進願望清單表格
    void updateWishMarks();         // 搜尋結果表格的 ★ 欄
    bool isWishTabActive() const;   // 現在是不是在「願望清單」分頁
    void clearDetail();             // 清空右側
    int  currentDealIndex() const;  // 目前選取的列，對應到 m_deals 的第幾筆
    const WishlistItem *currentWishItem() const;     // 願望清單表格目前選取的那筆（沒有就 nullptr）
    QString storeName(const QString &storeID) const;   // "1" → "Steam"

    CheapSharkClient *m_client;     // 負責上網的物件
    WishlistStore    *m_wishlist;   // 負責願望清單讀寫的物件
    ItadClient       *m_itad;       // 負責和 IsThereAnyDeal 溝通（價格歷史）
    SteamClient      *m_steam;      // 負責和 Steam 商店溝通（預告片）
    QPointer<TrailerDialog> m_trailerDialog;   // 目前開著的播放器；關掉後自動變 nullptr

    // ---- 搜尋條件區的元件 ----
    QLineEdit   *m_titleEdit;       // 遊戲名稱
    QComboBox   *m_storeCombo;      // 商店
    QSpinBox    *m_priceSpin;       // 價格上限
    QSpinBox    *m_ratingSpin;      // Steam 好評率下限
    QSpinBox    *m_metaSpin;        // Metacritic 下限
    QComboBox   *m_sortCombo;       // 排序方式
    QCheckBox   *m_descCheck;       // 反向排序
    QCheckBox   *m_onSaleCheck;     // 只顯示特價中
    QPushButton *m_searchBtn;       // 搜尋

    // ---- 結果區的元件 ----
    QTabWidget   *m_tabs;           // 分頁：「搜尋結果」/「願望清單」
    QTableWidget *m_table;
    QPushButton  *m_prevBtn;
    QPushButton  *m_nextBtn;
    QLabel       *m_pageLabel;      // 「第 1 / 20 頁」

    // ---- 願望清單分頁的元件 ----
    QTableWidget *m_wishTable;
    QPushButton  *m_refreshBtn;     // 更新價格
    QLabel       *m_wishStatusLabel;// 「上次更新：…」

    // ---- 右側詳情的元件 ----
    QLabel      *m_thumbLabel;      // 縮圖（QLabel 可以顯示文字，也可以 setPixmap 顯示圖片）
    QLabel      *m_infoLabel;       // 文字資訊（用 HTML 排版）
    QPushButton *m_buyBtn;
    QPushButton *m_wishBtn;         // 加入 / 移除願望清單
    QPushButton *m_compareBtn;     // 各平台比價
    QPushButton *m_historyBtn;      // 價格歷史
    QPushButton *m_trailerBtn;      // 觀看預告片

    // ---- 資料 ----
    QList<Deal>             m_deals;        // 目前這一頁的所有優惠
    QHash<QString, QString> m_storeNames;   // 對照表：storeID → 商店名稱
    QHash<QString, QPixmap> m_thumbCache;   // 快取：圖片網址 → 已下載的圖片（不重複下載）
    QString m_currentThumb;                 // 右側「現在應該顯示」哪張圖的網址
    QString m_detailGameID;                 // 右側「現在顯示」的是哪款遊戲（gameID）
    QString m_detailSteamAppID;             // 同上，Steam AppID（價格歷史、預告片要用）
    QString m_detailTitle;                  // 同上，遊戲名稱（圖表、播放器視窗標題用）
    int m_page = 0;                         // 目前第幾頁（從 0 算）
    int m_totalPages = 0;                   // 總頁數
    bool m_refreshingPrices = false;        // 願望清單價格是否正在更新中（避免重複按）
};
#endif // STEAM_VIEWER_H
