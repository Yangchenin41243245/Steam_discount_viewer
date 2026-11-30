// ============================================================================
// steam_viewer.cpp —— 主視窗的實作
//
// 程式執行的順序（建議照這個順序讀）：
//   建構函式 → setupUi() 畫介面 → fetchStores() 抓商店
//   → onStoresReady() 填下拉選單 → startNewSearch() → requestPage(0)
//   → （等網路）→ onDealsReady() 填表格 → 自動選第一列
//   → onCurrentRowChanged() → showDetail() → fetchImage()
//   → （等網路）→ onImageReady() 顯示縮圖
// ============================================================================

#include "steam_viewer.h"

#include <QtWidgets>          // 一次引入所有 Widgets 類別（和 BuiltinDialog 一樣）
#include <QDesktopServices>   // openUrl()：用系統預設瀏覽器開網址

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
// 而且之後要插一欄只要改這裡。ColCount 剛好等於欄位總數（7）。
enum Column { ColTitle, ColStore, ColNormal, ColSale, ColSavings, ColRating, ColMeta, ColCount };

// ============================================================================
// 建構函式
// ============================================================================
Steam_viewer::Steam_viewer(QWidget *parent)
    : QMainWindow(parent)
    , m_client(new CheapSharkClient(this))   // parent = this，視窗關閉時自動釋放
{
    setupUi();

    // 把 client 的「資料到了」訊號，接到視窗自己的槽。
    // 這是新式 connect 寫法：connect(發送者, &類別::訊號, 接收者, &類別::槽)
    // 和上課的 SIGNAL()/SLOT() 效果一樣，但打錯字時「編譯就會報錯」，比較安全。
    connect(m_client, &CheapSharkClient::storesReady,   this, &Steam_viewer::onStoresReady);
    connect(m_client, &CheapSharkClient::dealsReady,    this, &Steam_viewer::onDealsReady);
    connect(m_client, &CheapSharkClient::imageReady,    this, &Steam_viewer::onImageReady);
    connect(m_client, &CheapSharkClient::errorOccurred, this, &Steam_viewer::onError);

    statusBar()->showMessage("正在讀取商店清單…");   // QMainWindow 內建的狀態列
    m_client->fetchStores();   // 送出請求，馬上回傳；結果回來後 onStoresReady 會被呼叫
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
//   ├─ QSplitter（左右可拖曳分隔）
//   │   ├─ 左：m_table
//   │   └─ 右：QGroupBox「詳細資訊」── 裡面是 QVBoxLayout detailLayout
//   └─ QHBoxLayout pagerLayout（彈簧 + 上一頁 + 頁數 + 下一頁 + 彈簧）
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
    m_table = new QTableWidget(0, ColCount);   // 0 列、7 欄（列數等資料來了再設）
    m_table->setHorizontalHeaderLabels({"遊戲名稱", "商店", "原價", "特價", "折扣", "Steam 評價", "Metacritic"});
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);    // 點一格就選整列
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);   // 一次只能選一列
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);     // 不能編輯內容
    m_table->setAlternatingRowColors(true);                          // 斑馬紋
    m_table->verticalHeader()->setVisible(false);                    // 隱藏左邊的列號
    // 遊戲名稱那欄吃掉剩下的寬度，其他欄依內容自動調整寬度
    m_table->horizontalHeader()->setSectionResizeMode(ColTitle, QHeaderView::Stretch);
    for (int c = ColStore; c < ColCount; ++c)
        m_table->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);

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

    QVBoxLayout *detailLayout = new QVBoxLayout;
    detailLayout->addWidget(m_thumbLabel);
    detailLayout->addWidget(m_infoLabel, 1);   // 第二個參數 1 = stretch，多出來的高度給它
    detailLayout->addWidget(m_buyBtn);

    QGroupBox *detailBox = new QGroupBox("詳細資訊");
    detailBox->setLayout(detailLayout);
    detailBox->setMinimumWidth(260);

    // QSplitter：中間有一條可以用滑鼠拖曳的分隔線
    QSplitter *splitter = new QSplitter(Qt::Horizontal);
    splitter->addWidget(m_table);
    splitter->addWidget(detailBox);
    splitter->setStretchFactor(0, 3);   // 左:右 = 3:1
    splitter->setStretchFactor(1, 1);

    // ---------- 分頁 ----------
    m_prevBtn = new QPushButton("< 上一頁");
    m_nextBtn = new QPushButton("下一頁 >");
    m_pageLabel = new QLabel("-");

    QHBoxLayout *pagerLayout = new QHBoxLayout;
    pagerLayout->addStretch();          // 左右各一個彈簧 → 中間三個元件置中
    pagerLayout->addWidget(m_prevBtn);
    pagerLayout->addWidget(m_pageLabel);
    pagerLayout->addWidget(m_nextBtn);
    pagerLayout->addStretch();

    // ---------- 主版面 ----------
    // QMainWindow 不能直接 setLayout，要先做一個空白 QWidget 當「中央元件」，
    // 把 Layout 套在它身上，再 setCentralWidget。
    QWidget *central = new QWidget;
    QVBoxLayout *mainLayout = new QVBoxLayout(central);   // 傳 central 進去 = 直接套上
    mainLayout->addWidget(filterBox);
    mainLayout->addWidget(splitter, 1);    // 表格區吃掉多出來的高度
    mainLayout->addLayout(pagerLayout);
    setCentralWidget(central);

    // ---------- 訊號槽：使用者操作 ----------
    connect(m_searchBtn, &QPushButton::clicked,     this, &Steam_viewer::startNewSearch);
    connect(m_titleEdit, &QLineEdit::returnPressed, this, &Steam_viewer::startNewSearch);  // 按 Enter 也能搜尋
    connect(m_prevBtn,   &QPushButton::clicked,     this, &Steam_viewer::prevPage);
    connect(m_nextBtn,   &QPushButton::clicked,     this, &Steam_viewer::nextPage);
    connect(m_buyBtn,    &QPushButton::clicked,     this, &Steam_viewer::openCurrentDeal);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, &Steam_viewer::onCurrentRowChanged);
    // cellDoubleClicked 會帶 (row, column) 兩個參數，openCurrentDeal 沒有參數也能接：
    // 新式 connect 允許槽的參數比訊號少，多的會被忽略
    connect(m_table, &QTableWidget::cellDoubleClicked,    this, &Steam_viewer::openCurrentDeal);

    clearDetail();
    m_prevBtn->setEnabled(false);   // 還沒有資料，先停用分頁按鈕
    m_nextBtn->setEnabled(false);
}

// ============================================================================
// 搜尋與分頁
// ============================================================================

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
    // 預設選 Steam（storeID 是 "1"）。findData 依「隱藏資料」找是第幾項
    const int steamIndex = m_storeCombo->findData(QString("1"));
    if (steamIndex >= 0)
        m_storeCombo->setCurrentIndex(steamIndex);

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
    m_table->setSortingEnabled(true);   // 放完了，重新允許點欄位標題排序

    // 更新分頁資訊（畫面上從 1 開始算，所以 +1）
    m_pageLabel->setText(QString("第 %1 / %2 頁").arg(m_page + 1).arg(qMax(1, m_totalPages)));
    m_prevBtn->setEnabled(m_page > 0);                  // 不是第一頁才能按上一頁
    m_nextBtn->setEnabled(m_page + 1 < m_totalPages);   // 不是最後一頁才能按下一頁

    if (deals.isEmpty()) {
        statusBar()->showMessage("找不到符合條件的優惠");
        clearDetail();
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

void Steam_viewer::onCurrentRowChanged()
{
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

    // 縮圖：三種情況
    m_currentThumb = d.thumb;                 // 先登記「現在要顯示這張」
    if (d.thumb.isEmpty()) {
        m_thumbLabel->setText("（沒有圖片）");   // 1. 根本沒有圖
    } else if (m_thumbCache.contains(d.thumb)) {
        onImageReady(d.thumb, m_thumbCache.value(d.thumb));   // 2. 下載過，直接從快取拿
    } else {
        m_thumbLabel->setText("圖片載入中…");    // 3. 沒下載過，先顯示文字，送出下載
        m_client->fetchImage(d.thumb);          //    下載完會呼叫 onImageReady
    }
    m_buyBtn->setEnabled(true);
}

void Steam_viewer::clearDetail()
{
    m_currentThumb.clear();
    m_thumbLabel->setPixmap(QPixmap());   // 放一張空圖 = 清掉圖片
    m_thumbLabel->setText("選擇左邊的遊戲");
    m_infoLabel->clear();
    m_buyBtn->setEnabled(false);          // 沒選遊戲時不能按「前往商店」
}

void Steam_viewer::openCurrentDeal()
{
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
