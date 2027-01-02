// ============================================================================
// steam_viewer.cpp —— 主視窗的實作
//
// 程式執行的順序（建議照這個順序讀）：
//   建構函式 → setupUi() 畫介面 → fetchStores() 抓商店
//   → onStoresReady() 填下拉選單 → startNewSearch() → requestPage(0)
//   → （等網路）→ onDealsReady() 填表格 → 自動選第一列
//   → refreshDetail() → showDetail() → fetchImage()
//   → （等網路）→ onImageReady() 顯示縮圖
//
// 願望清單（另一條線，和上面同時進行）：
//   建構函式 → m_wishlist->load() 讀 JSON 檔 → fillWishTable() 填「願望清單」分頁
//   → refreshWishlistPrices() → fetchGames()
//   → （等網路）→ onGamesReady() → m_wishlist->updatePrices() 存檔
//   → emit changed() → onWishlistChanged() 重畫表格
// ============================================================================

#include "steam_viewer.h"

#include <QtWidgets>          // 一次引入所有 Widgets 類別（和 BuiltinDialog 一樣）
#include <QDesktopServices>   // openUrl()：用系統預設瀏覽器開網址
#include "pricehistorydialog.h"
#include "pricecomparisondialog.h"
#include "trailerdialog.h"

// ----------------------------------------------------------------------------
// NumberItem：會「照數值排序」的表格格子
//
// 問題：QTableWidget 預設用「文字」排序，"$9.99" 會排在 "$10.00" 後面
//       （因為字元 '9' > '1'），價格排序就亂了。
// 解法：繼承 QTableWidgetItem，畫面顯示文字（$9.99），
//       另外偷藏一個數字（9.99）在 UserRole+1，排序時改比這個數字。
//
// Qt::UserRole 是 Qt 保留給我們自己放資料的位置，不會顯示在畫面上。
// ----------------------------------------------------------------------------
class NumberItem : public QTableWidgetItem
{
public:
    NumberItem(const QString &text, double sortValue)
        : QTableWidgetItem(text)                       // 畫面上顯示的文字
    {
        setData(Qt::UserRole + 1, sortValue);           // 藏起來的排序用數字
        setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);   // 數字靠右對齊比較好看
    }
    // 表格排序時會呼叫 operator< 比大小，我們改成比藏起來的數字
    bool operator<(const QTableWidgetItem &other) const override
    {
        return data(Qt::UserRole + 1).toDouble() < other.data(Qt::UserRole + 1).toDouble();
    }
};

// 表格欄位編號。用 enum 取名字，程式裡寫 ColSale 比寫 3 好懂，
// 而且之後要插一欄只要改這裡。ColCount 剛好等於欄位總數（8）。
// ColWish 是「★ 在不在願望清單裡」那一欄。
enum Column { ColTitle, ColWish, ColStore, ColNormal, ColSale, ColSavings, ColRating, ColMeta, ColCount };

// 願望清單表格的欄位（W = Wishlist，和上面的名字分開）
enum WishColumn { WColTitle, WColStore, WColNormal, WColSale, WColSavings, WColAdded, WColLowest, WColCount };

// 價格顯示成文字：0 → 「免費」，其他 → "$19.99"
static QString priceText(double price)
{
    return price == 0 ? QString("免費") : QString("$%1").arg(price, 0, 'f', 2);
}

// ============================================================================
// 建構函式
// ============================================================================
Steam_viewer::Steam_viewer(QWidget *parent)
    : QMainWindow(parent)
    , m_client(new CheapSharkClient(this))   // parent = this，視窗關閉時自動釋放
    , m_wishlist(new WishlistStore(this))
    , m_itad(new ItadClient(this))
    , m_steam(new SteamClient(this))
{
    setupUi();

    // 把 client 的「資料到了」訊號，接到視窗自己的槽。
    // 這是新式 connect 寫法：connect(發送者, &類別::訊號, 接收者, &類別::槽)
    // 和上課的 SIGNAL()/SLOT() 效果一樣，但打錯字時「編譯就會報錯」，比較安全。
    connect(m_client, &CheapSharkClient::storesReady,   this, &Steam_viewer::onStoresReady);
    connect(m_client, &CheapSharkClient::dealsReady,    this, &Steam_viewer::onDealsReady);
    connect(m_client, &CheapSharkClient::imageReady,    this, &Steam_viewer::onImageReady);
    connect(m_client, &CheapSharkClient::imageFailed,   this, &Steam_viewer::onImageFailed);
    connect(m_client, &CheapSharkClient::gamesReady,    this, &Steam_viewer::onGamesReady);
    connect(m_client, &CheapSharkClient::errorOccurred, this, &Steam_viewer::onError);

    // 願望清單：資料變了就重畫；存檔失敗也用同一個 onError 顯示
    connect(m_wishlist, &WishlistStore::changed,       this, &Steam_viewer::onWishlistChanged);
    connect(m_wishlist, &WishlistStore::errorOccurred, this, &Steam_viewer::onError);

    // 讀取本機的願望清單檔。失敗（檔案壞掉）時跳對話盒提醒。
    // QTimer::singleShot(0, ...)：等建構函式跑完、視窗顯示出來之後才跳，
    // 不然對話盒會在主視窗出現之前就蹦出來。
    QString loadError;
    if (!m_wishlist->load(&loadError))
        QTimer::singleShot(0, this, [this, loadError]() {
            QMessageBox::warning(this, "願望清單", loadError);
        });
    fillWishTable();

    // IsThereAnyDeal 的 API key：從 AppData 的 settings.json 讀（沒有就等第一次按「價格歷史」時再問）
    m_itad->setApiKey(ItadClient::loadApiKey());

    statusBar()->showMessage("正在讀取商店清單…");   // QMainWindow 內建的狀態列
    m_client->fetchStores();   // 送出請求，馬上回傳；結果回來後 onStoresReady 會被呼叫
    refreshWishlistPrices();   // 同時更新願望清單的價格（清單是空的就什麼都不做）
}

Steam_viewer::~Steam_viewer() = default;
// 解構函式什麼都不用寫：所有元件都有 parent（物件樹），會自動釋放

// ============================================================================
// setupUi：建立所有元件和版面
//
// 整體版面（和 DialogExample 一樣是 Layout 嵌套）：
//
//   QVBoxLayout mainLayout（最外層，由上到下）
//   ├─ QGroupBox「搜尋條件」── 裡面是 QGridLayout filterLayout
//   └─ QSplitter（左右可拖曳分隔）
//       ├─ 左：QTabWidget m_tabs（分頁）
//       │   ├─ 「搜尋結果」── QVBoxLayout：m_table + pagerLayout（上一頁 / 頁數 / 下一頁）
//       │   └─ 「願望清單」── QVBoxLayout：m_wishTable + 下方一列（上次更新時間 + 更新價格）
//       └─ 右：QGroupBox「詳細資訊」── 裡面是 QVBoxLayout detailLayout
// ============================================================================
void Steam_viewer::setupUi()
{
    setWindowTitle("Steam 打折遊戲搜尋");
    resize(1150, 680);

    // ---------- 搜尋條件 ----------
    // 注意：這些 new 都沒傳 parent。等一下用 addWidget 放進 Layout、
    // Layout 再套到 GroupBox 上時，Qt 會自動把它們的 parent 設好。
    m_titleEdit = new QLineEdit;
    m_titleEdit->setPlaceholderText("輸入英文遊戲名稱，留空 = 不限");   // 灰色提示字
    m_titleEdit->setClearButtonEnabled(true);                          // 右邊的 ✕ 清除鈕

    m_storeCombo = new QComboBox;
    // addItem(顯示文字, 隱藏資料)：畫面顯示「全部商店」，實際取值用 currentData() 拿到 ""
    m_storeCombo->addItem("全部商店", QString());
    // 其他商店等 onStoresReady() 收到資料後再加進來

    m_priceSpin = new QSpinBox;
    m_priceSpin->setRange(0, 49);   // API：50 以上等於不限
    m_priceSpin->setPrefix("$ ");
    m_priceSpin->setSpecialValueText("不限");   // 值為最小值（0）時，改顯示「不限」

    m_ratingSpin = new QSpinBox;
    m_ratingSpin->setRange(0, 100);
    m_ratingSpin->setSingleStep(5);             // 每按一下箭頭 +5
    m_ratingSpin->setSuffix(" %");
    m_ratingSpin->setSpecialValueText("不限");

    m_metaSpin = new QSpinBox;
    m_metaSpin->setRange(0, 100);
    m_metaSpin->setSingleStep(5);
    m_metaSpin->setSpecialValueText("不限");

    // 排序：畫面顯示中文，隱藏資料放 API 規定的英文值
    m_sortCombo = new QComboBox;
    m_sortCombo->addItem("優惠評分",   "DealRating");
    m_sortCombo->addItem("折扣幅度",   "Savings");
    m_sortCombo->addItem("價格",       "Price");
    m_sortCombo->addItem("Steam 評價", "Reviews");
    m_sortCombo->addItem("Metacritic", "Metacritic");
    m_sortCombo->addItem("發行日期",   "Release");
    m_sortCombo->addItem("最近更新",   "Recent");
    m_sortCombo->addItem("名稱",       "Title");

    m_descCheck = new QCheckBox("反向排序");
    m_onSaleCheck = new QCheckBox("只顯示特價中");
    m_onSaleCheck->setChecked(true);

    m_searchBtn = new QPushButton("搜尋");
    m_searchBtn->setDefault(true);

    // QGridLayout：addWidget(元件, 列, 欄, 佔幾列, 佔幾欄)
    //        col0          col1       col2            col3      col4          col5
    // row0   遊戲名稱       [名稱輸入框（佔 3 欄）              ]  商店          [商店]
    // row1   價格上限       [價格]     Steam好評率≥     [好評]    Metacritic≥   [MC]
    // row2   排序          [排序]     □反向排序        □只特價                 [搜尋]
    QGridLayout *filterLayout = new QGridLayout;
    filterLayout->addWidget(new QLabel("遊戲名稱"),      0, 0);
    filterLayout->addWidget(m_titleEdit,                0, 1, 1, 3);
    filterLayout->addWidget(new QLabel("商店"),          0, 4);
    filterLayout->addWidget(m_storeCombo,               0, 5);
    filterLayout->addWidget(new QLabel("價格上限 (USD)"), 1, 0);
    filterLayout->addWidget(m_priceSpin,                1, 1);
    filterLayout->addWidget(new QLabel("Steam 好評率 ≥"), 1, 2);
    filterLayout->addWidget(m_ratingSpin,               1, 3);
    filterLayout->addWidget(new QLabel("Metacritic ≥"),  1, 4);
    filterLayout->addWidget(m_metaSpin,                 1, 5);
    filterLayout->addWidget(new QLabel("排序"),          2, 0);
    filterLayout->addWidget(m_sortCombo,                2, 1);
    filterLayout->addWidget(m_descCheck,                2, 2);
    filterLayout->addWidget(m_onSaleCheck,              2, 3);
    filterLayout->addWidget(m_searchBtn,                2, 5);
    // 視窗變寬時，只讓放輸入元件的欄（1、3、5）變寬，標籤欄維持原寬
    filterLayout->setColumnStretch(1, 1);
    filterLayout->setColumnStretch(3, 1);
    filterLayout->setColumnStretch(5, 1);

    QGroupBox *filterBox = new QGroupBox("搜尋條件");   // 有標題的外框
    filterBox->setLayout(filterLayout);

    // ---------- 結果表格 ----------
    m_table = new QTableWidget(0, ColCount);   // 0 列、8 欄（列數等資料來了再設）
    m_table->setHorizontalHeaderLabels({"遊戲名稱", "★", "商店", "原價", "特價", "折扣", "Steam 評價", "Metacritic"});
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);    // 點一格就選整列
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);   // 一次只能選一列
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);     // 不能編輯內容
    m_table->setAlternatingRowColors(true);                          // 斑馬紋
    m_table->verticalHeader()->setVisible(false);                    // 隱藏左邊的列號
    // 遊戲名稱那欄吃掉剩下的寬度，其他欄依內容自動調整寬度
    m_table->horizontalHeader()->setSectionResizeMode(ColTitle, QHeaderView::Stretch);
    for (int c = ColWish; c < ColCount; ++c)
        m_table->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    m_table->horizontalHeaderItem(ColWish)->setToolTip("在願望清單裡");

    // ---------- 願望清單表格（設定和上面的搜尋表格幾乎一樣）----------
    m_wishTable = new QTableWidget(0, WColCount);
    m_wishTable->setHorizontalHeaderLabels({"遊戲名稱", "最便宜的商店", "原價", "目前最低價", "折扣", "加入時價格", "歷史最低"});
    m_wishTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_wishTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_wishTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_wishTable->setAlternatingRowColors(true);
    m_wishTable->verticalHeader()->setVisible(false);
    m_wishTable->horizontalHeader()->setSectionResizeMode(WColTitle, QHeaderView::Stretch);
    for (int c = WColStore; c < WColCount; ++c)
        m_wishTable->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    m_wishTable->setSortingEnabled(true);
    m_wishTable->sortByColumn(WColTitle, Qt::AscendingOrder);   // 預設依名稱 A→Z

    m_refreshBtn = new QPushButton("更新價格");
    m_wishStatusLabel = new QLabel;

    // ---------- 右側詳情 ----------
    m_thumbLabel = new QLabel;
    m_thumbLabel->setAlignment(Qt::AlignCenter);
    m_thumbLabel->setMinimumHeight(110);
    m_thumbLabel->setFrameShape(QFrame::StyledPanel);   // 加一個框

    m_infoLabel = new QLabel;
    m_infoLabel->setWordWrap(true);                     // 太長自動換行
    m_infoLabel->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_infoLabel->setTextFormat(Qt::RichText);           // 允許用 HTML（粗體、顏色、刪除線）

    m_buyBtn = new QPushButton("前往商店頁面");
    m_wishBtn = new QPushButton("加入願望清單");   // 文字會依狀態切換，見 updateWishButton()
    m_compareBtn = new QPushButton("各平台比價");
    m_historyBtn = new QPushButton("📈 價格歷史");
    m_trailerBtn = new QPushButton("🎬 觀看預告片");

    QVBoxLayout *detailLayout = new QVBoxLayout;
    detailLayout->addWidget(m_thumbLabel);
    detailLayout->addWidget(m_infoLabel, 1);   // 第二個參數 1 = stretch，多出來的高度給它
    detailLayout->addWidget(m_wishBtn);
    detailLayout->addWidget(m_compareBtn);
    detailLayout->addWidget(m_historyBtn);
    detailLayout->addWidget(m_trailerBtn);
    detailLayout->addWidget(m_buyBtn);

    QGroupBox *detailBox = new QGroupBox("詳細資訊");
    detailBox->setLayout(detailLayout);
    detailBox->setMinimumWidth(260);

    // ---------- 上一頁 / 下一頁 ----------
    m_prevBtn = new QPushButton("< 上一頁");
    m_nextBtn = new QPushButton("下一頁 >");
    m_pageLabel = new QLabel("-");

    QHBoxLayout *pagerLayout = new QHBoxLayout;
    pagerLayout->addStretch();          // 左右各一個彈簧 → 中間三個元件置中
    pagerLayout->addWidget(m_prevBtn);
    pagerLayout->addWidget(m_pageLabel);
    pagerLayout->addWidget(m_nextBtn);
    pagerLayout->addStretch();

    // ---------- 左側的兩個分頁 ----------
    // QTabWidget 的每一頁都是一個 QWidget，所以先各做一個 QWidget，把 Layout 套上去
    QWidget *searchPage = new QWidget;
    QVBoxLayout *searchLayout = new QVBoxLayout(searchPage);
    searchLayout->setContentsMargins(0, 0, 0, 0);   // 分頁本身已經有邊框，裡面不用再留白
    searchLayout->addWidget(m_table, 1);
    searchLayout->addLayout(pagerLayout);

    QHBoxLayout *wishBarLayout = new QHBoxLayout;
    wishBarLayout->addWidget(m_wishStatusLabel);
    wishBarLayout->addStretch();
    wishBarLayout->addWidget(m_refreshBtn);

    QWidget *wishPage = new QWidget;
    QVBoxLayout *wishLayout = new QVBoxLayout(wishPage);
    wishLayout->setContentsMargins(0, 0, 0, 0);
    wishLayout->addWidget(m_wishTable, 1);
    wishLayout->addLayout(wishBarLayout);

    m_tabs = new QTabWidget;
    m_tabs->addTab(searchPage, "搜尋結果");   // 第 0 頁
    m_tabs->addTab(wishPage, "願望清單");     // 第 1 頁（標題會在 fillWishTable 加上數量）

    // QSplitter：中間有一條可以用滑鼠拖曳的分隔線
    QSplitter *splitter = new QSplitter(Qt::Horizontal);
    splitter->addWidget(m_tabs);
    splitter->addWidget(detailBox);
    splitter->setStretchFactor(0, 3);   // 左:右 = 3:1
    splitter->setStretchFactor(1, 1);

    // ---------- 主版面 ----------
    // QMainWindow 不能直接 setLayout，要先做一個空白 QWidget 當「中央元件」，
    // 把 Layout 套在它身上，再 setCentralWidget。
    QWidget *central = new QWidget;
    QVBoxLayout *mainLayout = new QVBoxLayout(central);   // 傳 central 進去 = 直接套上
    mainLayout->addWidget(filterBox);
    mainLayout->addWidget(splitter, 1);    // 表格區吃掉多出來的高度
    setCentralWidget(central);

    // ---------- 訊號槽：使用者操作 ----------
    connect(m_searchBtn, &QPushButton::clicked,     this, &Steam_viewer::onSearchTriggered);
    connect(m_titleEdit, &QLineEdit::returnPressed, this, &Steam_viewer::onSearchTriggered);  // 按 Enter 也能搜尋
    connect(m_prevBtn,   &QPushButton::clicked,     this, &Steam_viewer::prevPage);
    connect(m_nextBtn,   &QPushButton::clicked,     this, &Steam_viewer::nextPage);
    connect(m_buyBtn,    &QPushButton::clicked,     this, &Steam_viewer::openCurrentDeal);
    connect(m_wishBtn,   &QPushButton::clicked,     this, &Steam_viewer::toggleWishlist);
    connect(m_compareBtn, &QPushButton::clicked, this, &Steam_viewer::openPriceComparison);
    connect(m_historyBtn,&QPushButton::clicked,     this, &Steam_viewer::openPriceHistory);
    connect(m_trailerBtn,&QPushButton::clicked,     this, &Steam_viewer::openTrailer);
    connect(m_refreshBtn,&QPushButton::clicked,     this, &Steam_viewer::refreshWishlistPrices);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, &Steam_viewer::refreshDetail);
    // cellDoubleClicked 會帶 (row, column) 兩個參數，openCurrentDeal 沒有參數也能接：
    // 新式 connect 允許槽的參數比訊號少，多的會被忽略
    connect(m_table, &QTableWidget::cellDoubleClicked,    this, &Steam_viewer::openCurrentDeal);
    // 願望清單表格：操作方式和搜尋表格一樣
    connect(m_wishTable, &QTableWidget::itemSelectionChanged, this, &Steam_viewer::refreshDetail);
    connect(m_wishTable, &QTableWidget::cellDoubleClicked,    this, &Steam_viewer::openCurrentDeal);
    // 切換分頁時，右側改顯示「那一頁」選取的遊戲
    connect(m_tabs, &QTabWidget::currentChanged,              this, &Steam_viewer::refreshDetail);

    // ---------- 選單列 ----------
    // QMainWindow 內建 menuBar()。addAction 可以直接接一個 lambda 或槽
    QMenu *settingsMenu = menuBar()->addMenu("設定");
    settingsMenu->addAction("IsThereAnyDeal API Key…", this, &Steam_viewer::askApiKey);

    clearDetail();
    m_prevBtn->setEnabled(false);   // 還沒有資料，先停用分頁按鈕
    m_nextBtn->setEnabled(false);
}

// ============================================================================
// 搜尋與分頁
// ============================================================================

// 使用者主動搜尋：人在「願望清單」分頁時先切回「搜尋結果」，不然看不到結果。
// 啟動時的自動搜尋直接呼叫 startNewSearch()，不會把使用者從願望清單拉走。
void Steam_viewer::onSearchTriggered()
{
    m_tabs->setCurrentIndex(0);
    startNewSearch();
}

void Steam_viewer::startNewSearch()
{
    requestPage(0);   // 新搜尋一律從第一頁開始
}

void Steam_viewer::prevPage()
{
    if (m_page > 0)
        requestPage(m_page - 1);
}

void Steam_viewer::nextPage()
{
    if (m_page + 1 < m_totalPages)
        requestPage(m_page + 1);
}

// 把畫面上的條件收集成 DealQuery，交給 client 去抓
void Steam_viewer::requestPage(int page)
{
    DealQuery q;
    q.title          = m_titleEdit->text().trimmed();          // trimmed() 去掉前後空白
    q.storeID        = m_storeCombo->currentData().toString(); // 拿隱藏資料（storeID），不是顯示的名字
    q.upperPrice     = m_priceSpin->value();
    q.minSteamRating = m_ratingSpin->value();
    q.minMetacritic  = m_metaSpin->value();
    q.sortBy         = m_sortCombo->currentData().toString();  // 拿英文值
    q.desc           = m_descCheck->isChecked();
    q.onSaleOnly     = m_onSaleCheck->isChecked();
    q.pageNumber     = page;

    // 等待期間先停用分頁鈕，避免使用者狂按
    m_prevBtn->setEnabled(false);
    m_nextBtn->setEnabled(false);
    statusBar()->showMessage("搜尋中…");

    m_client->fetchDeals(q);   // 馬上回傳；結果會在 onDealsReady 收到
}

// ============================================================================
// API 回應（這些槽是「資料回來時」才被呼叫的）
// ============================================================================

void Steam_viewer::onStoresReady(const QList<StoreInfo> &stores)
{
    for (const StoreInfo &s : stores) {
        m_storeNames.insert(s.id, s.name);       // 存進對照表，表格顯示商店名稱時用
        if (s.active)
            m_storeCombo->addItem(s.name, s.id); // 營運中的才放進下拉選單
    }
    // 預設顯示全部商店，使用者仍可自行篩選 Steam 或其他商店。
    m_storeCombo->setCurrentIndex(0);

    fillWishTable();    // 商店名稱有了，願望清單的「商店」欄重填一次（之前只能顯示編號）
    startNewSearch();   // 商店清單好了，自動做第一次搜尋
}

void Steam_viewer::onDealsReady(const QList<Deal> &deals, int pageNumber, int totalPages)
{
    m_deals = deals;              // 存起來，之後點選某列時要用
    m_page = pageNumber;
    m_totalPages = totalPages;

    // 填資料前先關掉排序：開著排序時，每放一格表格就會重新排一次，
    // 列會一直跳動，格子會放錯列。全部放完再打開。
    m_table->setSortingEnabled(false);
    m_table->clearContents();
    m_table->setRowCount(deals.size());

    for (int i = 0; i < deals.size(); ++i) {
        const Deal &d = deals[i];

        // 遊戲名稱格：額外記住「我是 m_deals 的第 i 筆」
        // 因為使用者點欄位排序後，第 0 列不一定是 m_deals[0] 了
        QTableWidgetItem *titleItem = new QTableWidgetItem(d.title);
        titleItem->setData(Qt::UserRole, i);
        m_table->setItem(i, ColTitle, titleItem);

        // ★ 欄：在願望清單裡就顯示 ★。排序用的數字 1 / 0，點欄位標題可以把 ★ 排在一起
        const bool inWish = m_wishlist->contains(d.gameID);
        NumberItem *wishItem = new NumberItem(inWish ? "★" : "", inWish ? 1 : 0);
        wishItem->setTextAlignment(Qt::AlignCenter);
        wishItem->setForeground(QColor(230, 160, 0));   // 金色
        m_table->setItem(i, ColWish, wishItem);

        m_table->setItem(i, ColStore, new QTableWidgetItem(storeName(d.storeID)));

        // .arg(數字, 0, 'f', 2) = 固定顯示小數點後 2 位，例如 19.9 → "19.90"
        m_table->setItem(i, ColNormal, new NumberItem(QString("$%1").arg(d.normalPrice, 0, 'f', 2), d.normalPrice));

        NumberItem *saleItem = new NumberItem(QString("$%1").arg(d.salePrice, 0, 'f', 2), d.salePrice);
        if (d.salePrice == 0)
            saleItem->setText("免費");
        m_table->setItem(i, ColSale, saleItem);

        // qRound 四捨五入成整數：75.04 → 75
        NumberItem *savingsItem = new NumberItem(QString("-%1%").arg(qRound(d.savings)), d.savings);
        if (d.savings >= 75)
            savingsItem->setForeground(QColor(0, 150, 0));   // 大折扣標綠色
        m_table->setItem(i, ColSavings, savingsItem);

        // 有評論數才顯示評價，否則顯示 "-"（三元運算子：條件 ? 成立時 : 不成立時）
        const QString rating = d.steamRatingCount > 0
            ? QString("%1 (%2%)").arg(d.steamRatingText).arg(d.steamRatingPercent)
            : QString("-");
        m_table->setItem(i, ColRating, new NumberItem(rating, d.steamRatingPercent));

        m_table->setItem(i, ColMeta, new NumberItem(d.metacriticScore > 0 ? QString::number(d.metacriticScore) : "-",
                                                    d.metacriticScore));
    }
    // 放完了，重新允許點欄位標題排序。
    // 注意：setSortingEnabled(true) 會「立刻依排序欄重排一次」，而 Qt 預設的排序欄是
    // 第 0 欄（遊戲名稱）、Z→A，API 依「排序」下拉選單排好的順序就會被打亂。
    // 所以先用 setSortIndicator(-1, ...) 把排序欄清掉（-1 = 不依任何欄排序），
    // 表格就保持 API 給的順序；使用者之後點欄位標題，才在這一頁裡重新排序。
    // 每次新資料進來都清一次：換頁、重新搜尋時，一律回到 API 的順序。
    m_table->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);
    m_table->setSortingEnabled(true);

    // 更新分頁資訊（畫面上從 1 開始算，所以 +1）
    m_pageLabel->setText(QString("第 %1 / %2 頁").arg(m_page + 1).arg(qMax(1, m_totalPages)));
    m_prevBtn->setEnabled(m_page > 0);                  // 不是第一頁才能按上一頁
    m_nextBtn->setEnabled(m_page + 1 < m_totalPages);   // 不是最後一頁才能按下一頁

    if (deals.isEmpty()) {
        statusBar()->showMessage("找不到符合條件的優惠");
        refreshDetail();   // 不直接 clearDetail()：在願望清單分頁時，右側的內容要留著
    } else {
        statusBar()->showMessage(QString("本頁 %1 筆，雙擊可前往商店").arg(deals.size()), 5000);  // 5 秒後消失
        m_table->selectRow(0);   // 自動選第一列 → 觸發 itemSelectionChanged → 顯示詳情
    }
}

void Steam_viewer::onImageReady(const QString &url, const QPixmap &pixmap)
{
    m_thumbCache.insert(url, pixmap);   // 存進快取，下次點同一筆就不用再下載

    // 圖片下載要時間，這段期間使用者可能已經點到別筆遊戲了。
    // 只有「右側現在要的圖」就是這張時才顯示，否則會出現 A 遊戲配 B 的圖。
    if (url == m_currentThumb)
        m_thumbLabel->setPixmap(pixmap.scaled(m_thumbLabel->width() - 10, 200,
                                              Qt::KeepAspectRatio,          // 保持長寬比，不變形
                                              Qt::SmoothTransformation));   // 縮放品質較好
}

void Steam_viewer::onImageFailed(const QString &url)
{
    if (url == m_currentThumb)   // 同 onImageReady：已經點到別筆就不用管
        m_thumbLabel->setText("（圖片載入失敗）");
}

void Steam_viewer::onError(const QString &message)
{
    statusBar()->showMessage(message, 8000);
    // 出錯了要把分頁鈕恢復，不然會一直是停用狀態
    m_prevBtn->setEnabled(m_page > 0);
    m_nextBtn->setEnabled(m_page + 1 < m_totalPages);

    // 特別處理：一開始讀商店清單就失敗（例如沒網路），
    // 跳出對話盒提醒，並照樣嘗試搜尋一次（用「全部商店」）
    if (m_storeNames.isEmpty() && m_deals.isEmpty() && message.startsWith("讀取商店清單")) {
        QMessageBox::warning(this, "連線錯誤", message);
        startNewSearch();
    }
}

// ============================================================================
// 右側詳情
// ============================================================================

// 目前選的列 → 對應 m_deals 的第幾筆（讀出當初藏在名稱格的 UserRole）
int Steam_viewer::currentDealIndex() const
{
    const int row = m_table->currentRow();
    if (row < 0)
        return -1;   // 沒選任何列
    QTableWidgetItem *item = m_table->item(row, ColTitle);
    return item ? item->data(Qt::UserRole).toInt() : -1;
}

// 右側要顯示什麼，看「現在在哪個分頁」決定
void Steam_viewer::refreshDetail()
{
    if (isWishTabActive()) {
        // 寫在 if 小括號裡宣告變數：只在這個 if 裡用得到，而且順便檢查不是 nullptr
        if (const WishlistItem *item = currentWishItem())
            showWishDetail(*item);
        else
            clearDetail();
        return;
    }

    const int idx = currentDealIndex();
    if (idx >= 0 && idx < m_deals.size())   // 檢查範圍，避免存取越界
        showDetail(idx);
    else
        clearDetail();
}

void Steam_viewer::showDetail(int dealIndex)
{
    const Deal &d = m_deals[dealIndex];

    // 用 HTML 組出右側的文字（QLabel 設成 RichText 才看得懂 HTML）
    // toHtmlEscaped()：遊戲名稱裡如果有 < > & 這類字元，先轉成 &lt; 等，
    // 否則會被當成 HTML 標籤而顯示錯誤
    QString html = QString("<h3>%1</h3>").arg(d.title.toHtmlEscaped());
    html += QString("<p>商店：%1</p>").arg(storeName(d.storeID).toHtmlEscaped());
    // <s> 刪除線（原價）、<b> 粗體（特價）
    html += QString("<p>原價：<s>$%1</s><br>特價：<b style='font-size:15pt;color:#2a7a2a'>$%2</b>（-%3%）</p>")
                .arg(d.normalPrice, 0, 'f', 2)
                .arg(d.salePrice, 0, 'f', 2)
                .arg(qRound(d.savings));
    if (d.steamRatingCount > 0)
        html += QString("<p>Steam 評價：%1，好評 %2%（%3 則）</p>")
                    .arg(d.steamRatingText.toHtmlEscaped())
                    .arg(d.steamRatingPercent)
                    .arg(d.steamRatingCount);
    if (d.metacriticScore > 0)
        html += QString("<p>Metacritic：%1</p>").arg(d.metacriticScore);
    if (d.releaseDate > 0)   // Unix 秒數 → 日期文字
        html += QString("<p>發行日期：%1</p>")
                    .arg(QDateTime::fromSecsSinceEpoch(d.releaseDate).toString("yyyy-MM-dd"));
    if (!d.steamAppID.isEmpty())
        html += QString("<p>Steam AppID：%1</p>").arg(d.steamAppID);
    m_infoLabel->setText(html);

    showThumb(d.thumb);
    m_detailGameID = d.gameID;
    m_detailSteamAppID = d.steamAppID;
    m_detailTitle = d.title;
    m_buyBtn->setEnabled(true);
    updateWishButton();
    updateSteamButtons();
}

// 縮圖：三種情況（搜尋結果、願望清單共用）
void Steam_viewer::showThumb(const QString &url)
{
    m_currentThumb = url;                 // 先登記「現在要顯示這張」
    if (url.isEmpty()) {
        m_thumbLabel->setPixmap(QPixmap());
        m_thumbLabel->setText("（沒有圖片）");   // 1. 根本沒有圖
    } else if (m_thumbCache.contains(url)) {
        onImageReady(url, m_thumbCache.value(url));   // 2. 下載過，直接從快取拿
    } else {
        m_thumbLabel->setPixmap(QPixmap());
        m_thumbLabel->setText("圖片載入中…");    // 3. 沒下載過，先顯示文字，送出下載
        m_client->fetchImage(url);              //    下載完會呼叫 onImageReady
    }
}

void Steam_viewer::clearDetail()
{
    m_currentThumb.clear();
    m_thumbLabel->setPixmap(QPixmap());   // 放一張空圖 = 清掉圖片
    m_thumbLabel->setText("選擇左邊的遊戲");
    m_infoLabel->clear();
    m_buyBtn->setEnabled(false);          // 沒選遊戲時不能按「前往商店」
    m_detailGameID.clear();
    m_detailSteamAppID.clear();
    m_detailTitle.clear();
    updateWishButton();
    updateSteamButtons();
}

void Steam_viewer::openCurrentDeal()
{
    if (isWishTabActive()) {
        // 願望清單：開「目前最便宜那家商店」的優惠
        const WishlistItem *item = currentWishItem();
        if (item && !item->dealID.isEmpty())
            QDesktopServices::openUrl(CheapSharkClient::redirectUrl(item->dealID));
        return;
    }

    const int idx = currentDealIndex();
    if (idx < 0 || idx >= m_deals.size())
        return;
    // 用系統預設瀏覽器打開 CheapShark 的轉址連結
    QDesktopServices::openUrl(CheapSharkClient::redirectUrl(m_deals[idx].dealID));
}

// storeID → 商店名稱；對照表裡找不到（例如商店清單沒抓到）就顯示「商店 #編號」
QString Steam_viewer::storeName(const QString &storeID) const
{
    return m_storeNames.value(storeID, "商店 #" + storeID);
}

// ============================================================================
// 願望清單
// ============================================================================

bool Steam_viewer::isWishTabActive() const
{
    return m_tabs->currentIndex() == 1;   // 第 1 頁是「願望清單」
}

// 願望清單表格目前選的那一列 → 清單裡的哪一筆
// 和 currentDealIndex() 同一招：填表時把 gameID 藏在名稱格的 UserRole
const WishlistItem *Steam_viewer::currentWishItem() const
{
    const int row = m_wishTable->currentRow();
    if (row < 0)
        return nullptr;
    QTableWidgetItem *item = m_wishTable->item(row, WColTitle);
    return item ? m_wishlist->find(item->data(Qt::UserRole).toString()) : nullptr;
}

// 按鈕文字跟著狀態變：在清單裡 → 「移除」，不在 → 「加入」
void Steam_viewer::updateWishButton()
{
    if (m_detailGameID.isEmpty()) {
        m_wishBtn->setText("加入願望清單");
        m_wishBtn->setEnabled(false);
        return;
    }
    m_wishBtn->setEnabled(true);
    m_wishBtn->setText(m_wishlist->contains(m_detailGameID) ? "★ 從願望清單移除" : "☆ 加入願望清單");
}

void Steam_viewer::toggleWishlist()
{
    if (m_detailGameID.isEmpty())
        return;

    if (m_wishlist->contains(m_detailGameID)) {
        m_wishlist->remove(m_detailGameID);   // 會 emit changed() → onWishlistChanged()
        statusBar()->showMessage("已從願望清單移除", 3000);
        return;
    }

    // 只有「搜尋結果」那邊才會出現不在清單裡的遊戲，所以從 m_deals 拿資料
    const int idx = currentDealIndex();
    if (idx >= 0 && idx < m_deals.size() && m_deals[idx].gameID == m_detailGameID) {
        m_wishlist->add(m_deals[idx]);
        statusBar()->showMessage("已加入願望清單", 3000);
    }
}

void Steam_viewer::refreshWishlistPrices()
{
    if (m_refreshingPrices || m_wishlist->items().isEmpty())
        return;
    m_refreshingPrices = true;
    m_refreshBtn->setEnabled(false);
    m_wishStatusLabel->setText("正在更新價格…");
    m_client->fetchGames(m_wishlist->gameIDs());   // 結果會在 onGamesReady 收到
}

void Steam_viewer::onGamesReady(const QList<GamePrice> &prices)
{
    m_refreshingPrices = false;
    // updatePrices 會存檔並 emit changed() → onWishlistChanged() → fillWishTable()
    // 沒有任何一筆更新（例如全部失敗）時不會 emit，所以這裡自己再填一次，把按鈕恢復
    m_wishlist->updatePrices(prices);
    fillWishTable();
    if (!prices.isEmpty())
        statusBar()->showMessage(QString("已更新 %1 款願望清單遊戲的價格").arg(prices.size()), 5000);
}

void Steam_viewer::onWishlistChanged()
{
    fillWishTable();
    updateWishMarks();
    updateWishButton();
}

// 把 m_wishlist 的資料填進願望清單表格
void Steam_viewer::fillWishTable()
{
    // 重填會把選取清掉，先記住「原本選哪一款、第幾列」，填完再選回去
    const WishlistItem *cur = currentWishItem();
    const QString keepID = cur ? cur->gameID : QString();
    const int keepRow = m_wishTable->currentRow();

    const QList<WishlistItem> &items = m_wishlist->items();

    // blockSignals(true)：暫時不發任何訊號。
    // 重填過程中選取會一直變，不擋的話 itemSelectionChanged 會觸發很多次 refreshDetail
    m_wishTable->blockSignals(true);
    m_wishTable->setSortingEnabled(false);   // 原因同 onDealsReady
    m_wishTable->clearContents();
    m_wishTable->setRowCount(items.size());

    QDateTime newest;   // 最近一次更新價格的時間，顯示在下面
    for (int i = 0; i < items.size(); ++i) {
        const WishlistItem &w = items[i];

        QTableWidgetItem *titleItem = new QTableWidgetItem(w.title);
        titleItem->setData(Qt::UserRole, w.gameID);   // 藏 gameID，點選時用來找回這一筆
        titleItem->setToolTip("加入於 " + w.addedAt.toString("yyyy-MM-dd hh:mm"));
        m_wishTable->setItem(i, WColTitle, titleItem);

        m_wishTable->setItem(i, WColStore, new QTableWidgetItem(storeName(w.storeID)));
        m_wishTable->setItem(i, WColNormal, new NumberItem(priceText(w.normalPrice), w.normalPrice));

        // 目前最低價：比加入時便宜 → 綠色；等於（或低於）歷史最低 → 再加粗
        NumberItem *saleItem = new NumberItem(priceText(w.salePrice), w.salePrice);
        if (w.salePrice < w.priceWhenAdded - 0.005) {   // 浮點數比較留一點誤差
            saleItem->setForeground(QColor(0, 150, 0));
            saleItem->setToolTip(QString("比加入時便宜 $%1").arg(w.priceWhenAdded - w.salePrice, 0, 'f', 2));
        }
        if (w.lowestEver > 0 && w.salePrice <= w.lowestEver + 0.005) {
            QFont f = saleItem->font();
            f.setBold(true);
            saleItem->setFont(f);
            saleItem->setToolTip("目前是歷史最低價！");
        }
        m_wishTable->setItem(i, WColSale, saleItem);

        NumberItem *savingsItem = new NumberItem(QString("-%1%").arg(qRound(w.savings)), w.savings);
        if (w.savings >= 75)
            savingsItem->setForeground(QColor(0, 150, 0));
        m_wishTable->setItem(i, WColSavings, savingsItem);

        m_wishTable->setItem(i, WColAdded, new NumberItem(priceText(w.priceWhenAdded), w.priceWhenAdded));
        m_wishTable->setItem(i, WColLowest, new NumberItem(w.lowestEver > 0 ? priceText(w.lowestEver) : "-",
                                                           w.lowestEver));

        if (w.lastChecked.isValid() && (!newest.isValid() || w.lastChecked > newest))
            newest = w.lastChecked;
    }
    m_wishTable->setSortingEnabled(true);

    // 選回原本那一款；找不到（例如剛被移除）就選同一個位置的列
    int selectRow = -1;
    for (int r = 0; r < m_wishTable->rowCount() && !keepID.isEmpty(); ++r) {
        if (m_wishTable->item(r, WColTitle)->data(Qt::UserRole).toString() == keepID) {
            selectRow = r;
            break;
        }
    }
    if (selectRow < 0 && keepRow >= 0 && m_wishTable->rowCount() > 0)
        selectRow = qMin(keepRow, m_wishTable->rowCount() - 1);
    if (selectRow >= 0)
        m_wishTable->selectRow(selectRow);
    m_wishTable->blockSignals(false);

    // 分頁標題顯示數量、下方顯示上次更新時間
    m_tabs->setTabText(1, QString("願望清單 (%1)").arg(items.size()));
    if (!m_refreshingPrices) {
        m_refreshBtn->setEnabled(!items.isEmpty());
        if (items.isEmpty())
            m_wishStatusLabel->setText("在「搜尋結果」選一款遊戲，按右側的「加入願望清單」");
        else
            m_wishStatusLabel->setText("上次更新價格：" + newest.toString("yyyy-MM-dd hh:mm"));
    }

    if (isWishTabActive())
        refreshDetail();   // 剛才擋掉了訊號，所以自己更新右側
}

// 搜尋結果表格的 ★ 欄：願望清單變動後重新標記
void Steam_viewer::updateWishMarks()
{
    m_table->setSortingEnabled(false);   // 改排序用的資料時先關掉，免得改到一半列就跳走
    for (int r = 0; r < m_table->rowCount(); ++r) {
        QTableWidgetItem *titleItem = m_table->item(r, ColTitle);
        QTableWidgetItem *wishItem  = m_table->item(r, ColWish);
        if (!titleItem || !wishItem)
            continue;
        const int idx = titleItem->data(Qt::UserRole).toInt();
        if (idx < 0 || idx >= m_deals.size())
            continue;
        const bool inWish = m_wishlist->contains(m_deals[idx].gameID);
        wishItem->setText(inWish ? "★" : "");
        wishItem->setData(Qt::UserRole + 1, inWish ? 1 : 0);   // NumberItem 排序用的數字
    }
    m_table->setSortingEnabled(true);
}

// 右側顯示願望清單的一筆（和 showDetail 類似，但多了「加入時價格」「歷史最低」）
void Steam_viewer::showWishDetail(const WishlistItem &w)
{
    QString html = QString("<h3>%1</h3>").arg(w.title.toHtmlEscaped());
    html += QString("<p>目前最便宜：%1</p>").arg(storeName(w.storeID).toHtmlEscaped());
    html += QString("<p>原價：<s>%1</s><br>目前：<b style='font-size:15pt;color:#2a7a2a'>%2</b>（-%3%）</p>")
                .arg(priceText(w.normalPrice), priceText(w.salePrice))
                .arg(qRound(w.savings));

    // 和加入時比較：便宜了多少 / 貴了多少
    const double diff = w.salePrice - w.priceWhenAdded;
    QString compare;
    if (diff < -0.005)
        compare = QString("<span style='color:#2a7a2a'>（便宜了 $%1）</span>").arg(-diff, 0, 'f', 2);
    else if (diff > 0.005)
        compare = QString("<span style='color:#b03030'>（貴了 $%1）</span>").arg(diff, 0, 'f', 2);
    html += QString("<p>加入時價格：%1 %2</p>").arg(priceText(w.priceWhenAdded), compare);

    if (w.lowestEver > 0)
        html += QString("<p>歷史最低：%1</p>").arg(priceText(w.lowestEver));
    html += QString("<p>加入時間：%1<br>上次更新：%2</p>")
                .arg(w.addedAt.toString("yyyy-MM-dd hh:mm"),
                     w.lastChecked.isValid() ? w.lastChecked.toString("yyyy-MM-dd hh:mm") : QString("-"));
    if (!w.steamAppID.isEmpty())
        html += QString("<p>Steam AppID：%1</p>").arg(w.steamAppID);
    m_infoLabel->setText(html);

    showThumb(w.thumb);
    m_detailGameID = w.gameID;
    m_detailSteamAppID = w.steamAppID;
    m_detailTitle = w.title;
    m_buyBtn->setEnabled(!w.dealID.isEmpty());
    updateWishButton();
    updateSteamButtons();
}

// ============================================================================
// 價格歷史（IsThereAnyDeal）
// ============================================================================

void Steam_viewer::openPriceComparison()
{
    if (m_detailGameID.isEmpty())
        return;
    auto *dlg = new PriceComparisonDialog(m_client, m_detailGameID, m_detailTitle, m_storeNames, this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->show();
}

void Steam_viewer::updateSteamButtons()
{
    // 比價只需要 CheapShark 的 gameID，不需要 Steam AppID 或 ITAD API Key。
    m_compareBtn->setEnabled(!m_detailGameID.isEmpty());
    m_compareBtn->setToolTip(m_detailGameID.isEmpty() ? "請先選擇遊戲" : "比較這款遊戲在所有有報價商店的價格");
    // 價格歷史和預告片都是用 Steam AppID 去查的，沒有 AppID（例如不在 Steam 上賣）就不能按
    const bool ok = !m_detailSteamAppID.isEmpty();
    m_historyBtn->setEnabled(ok);
    m_historyBtn->setToolTip(ok ? "查看這款遊戲在 Steam 上的價格變化" : "這款遊戲沒有 Steam AppID，無法查詢");
    m_trailerBtn->setEnabled(ok);
    m_trailerBtn->setToolTip(ok ? "播放 Steam 商店頁上的預告片" : "這款遊戲沒有 Steam AppID，無法查詢");
}

void Steam_viewer::openPriceHistory()
{
    if (m_detailSteamAppID.isEmpty())
        return;
    // 第一次使用還沒有 key：先請使用者輸入，取消就不開
    if (!m_itad->hasApiKey() && !askApiKey())
        return;

    // 非強制回應視窗：new 出來用 show() 開，不用 exec()。
    // WA_DeleteOnClose：使用者關掉視窗時自動 delete，不用自己管記憶體
    PriceHistoryDialog *dlg = new PriceHistoryDialog(m_itad, m_detailSteamAppID, m_detailTitle, this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->show();
}

// 預告片（Steam 商店，不需要 API key）
void Steam_viewer::openTrailer()
{
    if (m_detailSteamAppID.isEmpty())
        return;
    // 一次只開一個播放器，不然兩部影片的聲音會混在一起
    delete m_trailerDialog;
    m_trailerDialog = new TrailerDialog(m_steam, m_detailSteamAppID, m_detailTitle, this);
    m_trailerDialog->setAttribute(Qt::WA_DeleteOnClose);
    m_trailerDialog->show();
}

bool Steam_viewer::askApiKey()
{
    bool ok = false;
    // QInputDialog::getText：跳出一個只有一個輸入框的對話盒。
    // Password 模式：輸入的字顯示成 ●，旁邊的人看不到 key
    const QString key = QInputDialog::getText(
        this, "IsThereAnyDeal API Key",
        "請輸入 IsThereAnyDeal 的 API Key\n（到 https://isthereanydeal.com/apps/my/ 申請）：",
        QLineEdit::Password, m_itad->apiKey(), &ok).trimmed();
    if (!ok || key.isEmpty())
        return false;

    QString error;
    if (!ItadClient::saveApiKey(key, &error))
        QMessageBox::warning(this, "IsThereAnyDeal API Key", "無法儲存 API Key：" + error
                             + "\n（這次執行期間仍可使用）");
    m_itad->setApiKey(key);
    statusBar()->showMessage("已儲存 IsThereAnyDeal API Key", 3000);
    return true;
}
