# Steam 打折遊戲搜尋 —— 程式原理說明

---

## 1. 這個程式在做什麼？

使用者在視窗上選好條件（商店、價格上限、好評率……），按下「搜尋」，程式就去 **CheapShark 網站**拿到目前打折的遊戲，顯示成表格。點一列可以看詳情和縮圖，雙擊可以開瀏覽器去商店頁面。

程式本身**沒有任何遊戲資料**，所有資料都是即時從網路上「問」來的。負責回答問題的那個網站服務，就叫 **API**。

---

## 2. 先搞懂三個名詞：API、HTTP、JSON

### API：給程式用的網址

一般網頁是給人看的（有排版、圖片、按鈕）；API 也是網址，但回傳的是**給程式讀的純資料**。

**動手試試**：把下面這行貼到瀏覽器網址列：

```
https://www.cheapshark.com/api/1.0/deals?storeID=1&pageSize=2&onSale=1
```

你會看到一堆文字，那就是 API 的回答。我們的程式做的事，跟你剛剛用瀏覽器做的**一模一樣**，只是改由程式送出、由程式讀結果。

### 網址的組成

```
https://www.cheapshark.com/api/1.0/deals ? storeID=1 & pageSize=2 & onSale=1
└────────── 要問哪個服務 ──────────────┘   └──────── 參數（問題的條件）────────┘
```

- `?` 後面是參數，每個參數是 `名稱=值`，用 `&` 隔開
- 這個網址的意思就是：「給我 Steam（storeID=1）上特價中（onSale=1）的遊戲，一次 2 筆（pageSize=2）」
- 程式裡的 `DealQuery` 就是把畫面上的條件，變成這些參數（見 `CheapSharkClient::fetchDeals`）

### HTTP：問與答的規則

瀏覽器（或我們的程式）送出一個**請求 (Request)**，伺服器回一個**回應 (Response)**。回應有三個部分：

| 部分 | 內容 | 我們用來做什麼 |
| --- | --- | --- |
| 狀態碼 | `200` 成功、`404` 找不到、`429` 太頻繁 | 判斷有沒有成功（`checkReply`） |
| 標頭 (Header) | 一些附加資訊 | 讀 `X-Total-Page-Count` 得到總頁數 |
| 內容 (Body) | 真正的資料 | 讀出 JSON |

我們只用 **GET** 請求，也就是「我要拿資料」。

### JSON：資料的格式

API 回傳的資料長這樣（簡化過）：

```json
[
  {
    "title": "Hades",
    "storeID": "1",
    "salePrice": "12.49",
    "normalPrice": "24.99",
    "savings": "50.020008",
    "steamRatingText": "Overwhelmingly Positive",
    "steamRatingPercent": "98",
    "thumb": "https://.../capsule_sm_120.jpg"
  },
  { ... 下一個遊戲 ... }
]
```

只有兩種結構要認得：

- `[ ... ]` **陣列**：一串東西 → Qt 用 `QJsonArray`
- `{ "名稱": 值, ... }` **物件**：一組「名稱 → 值」 → Qt 用 `QJsonObject`，取值寫 `obj["title"]`

所以上面那份資料是「一個陣列，裡面每個元素是一個遊戲物件」。

> CheapShark 有個怪癖：價格這些數字是用**字串**回傳的（`"12.49"` 有引號）。所以程式寫了 `toNumber()`，先取字串再轉成數字，就跟 DialogExample 裡的 `toInt()` 一樣的概念。

---

## 3. 檔案分工

```
Steam_discount_viewer/
├─ main.cpp                 建立視窗、進入事件迴圈（和之前所有專案一樣）
├─ steam_viewer.h / .cpp    主視窗：介面、讀取條件、顯示結果
├─ cheapsharkclient.h / .cpp 專門和 CheapShark 溝通：送請求、解析 JSON
└─ CMakeLists.txt           加入了 Network 模組和 cheapsharkclient 兩個檔案
```

**為什麼要拆成兩個類別？**

```
┌──────────────────┐   fetchDeals(條件)    ┌─────────────────────┐      HTTP      ┌────────────┐
│   Steam_viewer   │ ────────────────────→ │  CheapSharkClient   │ ─────────────→ │ CheapShark │
│  （介面，負責看） │                       │ （負責上網、解析）    │                │   網站     │
│                  │ ←──────────────────── │                     │ ←───────────── │            │
└──────────────────┘   emit dealsReady(...) └─────────────────────┘      JSON      └────────────┘
```

- `Steam_viewer` 完全不知道網址、JSON 長怎樣，它只會說「幫我抓這些條件的資料」，然後等訊號
- `CheapSharkClient` 完全不碰畫面，它只負責拿資料、轉成 `Deal`，再用訊號通知

好處：之後要加 Steam API，就再寫一個 `SteamClient`，主視窗幾乎不用改。

---

## 4. 最重要的觀念：非同步（為什麼要用訊號等資料）

### 如果「同步」等會怎樣？

直覺的寫法可能是這樣（**錯誤示範**）：

```cpp
QString data = 上網拿資料(網址);   // 等 3 秒……
填進表格(data);
```

問題在於，等待網路回應的那 3 秒，程式卡在這一行，`main()` 裡的 `exec()` 事件迴圈就沒辦法處理任何事情：視窗不能拖、按鈕按不動、畫面不會重畫，Windows 還會顯示「沒有回應」。

> 這和你在 BuiltinDialog 進度對話盒迴圈裡要呼叫 `qApp->processEvents()` 是同一個問題：程式一直佔著，事件迴圈就動不了。

### Qt 的做法：先下單，好了再通知

把它想成去速食店點餐，拿到一個**取餐呼叫器**：

1. 點餐（送出請求）：`m_manager->get(request)`，**馬上**拿到呼叫器 `QNetworkReply*`
2. 你回座位做別的事：函式直接結束，事件迴圈繼續處理滑鼠、重畫畫面
3. 餐好了，呼叫器響（`reply` 發出 `finished` 訊號）
4. 你去取餐（執行事先 connect 好的程式，讀資料、填表格）

程式碼對應：

```cpp
QNetworkReply *reply = m_manager->get(request);          // ① 點餐，拿呼叫器（馬上回傳）

connect(reply, &QNetworkReply::finished, this, [=]() {   // ② 登記「響了要做什麼」
    // ④ 這裡面的程式「之後」才會執行
    reply->deleteLater();
    QJsonArray arr = QJsonDocument::fromJson(reply->readAll()).array();
    ...
    emit dealsReady(deals, page, totalPages);           // ⑤ 通知主視窗
});
// ③ 函式到這裡就結束了，資料還沒回來，畫面照常運作
```

### `[=]() { ... }` 這是什麼？

這是 **lambda**，一個「沒有名字的小函式」，可以直接寫在 `connect` 裡，就不用另外在 `.h` 宣告一個槽。

```
[this, reply, page]   ( )          { ... }
└─ 捕獲清單 ─┘         └參數┘      └內容┘
 lambda 裡要用到外面的哪些變數
```

為什麼要「捕獲」？因為 lambda 是**之後**才執行的，那時外面的函式早就結束、區域變數都消失了，所以要先把需要的值帶進去。

---

## 5. 從按下「搜尋」到表格出現：完整流程

照這個順序對照程式碼，就能看懂整個程式：

| 步驟 | 發生什麼事 | 程式碼位置 |
| --- | --- | --- |
| 1 | 使用者按「搜尋」，`clicked` 訊號觸發槽 | `setupUi()` 最後的 `connect` |
| 2 | 讀取畫面上每個元件的值，填進 `DealQuery` | `Steam_viewer::requestPage()` |
| 3 | 把條件組成網址參數，送出 GET 請求 | `CheapSharkClient::fetchDeals()` |
| 4 | 函式馬上回傳，狀態列顯示「搜尋中…」，畫面正常 | |
| 5 | （等待網路……） | |
| 6 | 回應到了，`reply` 發出 `finished`，執行 lambda | `fetchDeals()` 裡的 lambda |
| 7 | 檢查錯誤（沒網路？429？） | `CheapSharkClient::checkReply()` |
| 8 | 讀標頭拿總頁數，解析 JSON，轉成 `QList<Deal>` | 同上 lambda |
| 9 | `emit dealsReady(...)` | |
| 10 | 主視窗的槽收到資料，填進表格、更新分頁按鈕 | `Steam_viewer::onDealsReady()` |
| 11 | 自動選第一列，觸發 `itemSelectionChanged` | `m_table->selectRow(0)` |
| 12 | 右側顯示詳情；縮圖沒下載過就再送一次請求 | `showDetail()` → `fetchImage()` |
| 13 | 圖片回來了，顯示出來並存進快取 | `onImageReady()` |

程式一開啟時還會多兩步：先抓商店清單（`fetchStores`），在 `onStoresReady` 裡填好下拉選單，再自動執行第一次搜尋。

---

## 6. JSON 解析：一行一行看

以 `fetchStores()` 為例，API 回傳：

```json
[ {"storeID":"1", "storeName":"Steam", "isActive":1}, {"storeID":"2", ...} ]
```

程式：

```cpp
QByteArray raw  = reply->readAll();               // 原始文字（bytes）
QJsonDocument doc = QJsonDocument::fromJson(raw); // 解析成 JSON 文件
QJsonArray arr  = doc.array();                    // 最外層是 [ ]，所以取 array

for (const QJsonValue &v : arr) {                 // 一個一個元素看
    QJsonObject o = v.toObject();                 // 每個元素是 { }
    StoreInfo s;
    s.id   = o["storeID"].toString();             // 用名稱取值
    s.name = o["storeName"].toString();
    stores.append(s);
}
```

口訣：**看到 `[ ]` 用 `.array()`，看到 `{ }` 用 `.toObject()`，取值用 `["名稱"]`。**

---

## 7. 介面版面

```
QMainWindow
└─ centralWidget（QWidget）
   └─ QVBoxLayout mainLayout（由上到下）
      ├─ QGroupBox「搜尋條件」
      │   └─ QGridLayout（3 列 × 6 欄：標籤 + 輸入元件）
      ├─ QSplitter（左右可拖曳）
      │   ├─ QTableWidget（結果表格）
      │   └─ QGroupBox「詳細資訊」
      │       └─ QVBoxLayout（縮圖 / 文字 / 按鈕）
      └─ QHBoxLayout（彈簧 + 上一頁 + 頁數 + 下一頁 + 彈簧）
```

- 跟 DialogExample 一樣是 **Layout 嵌套**，只是多了兩個新元件：
  - `QGroupBox`：有標題的外框
  - `QSplitter`：中間有一條可以拖曳的分隔線
- `QMainWindow` 不能直接 `setLayout`，要先做一個空的 `QWidget`，Layout 套在它身上，再 `setCentralWidget`
- `statusBar()` 是 `QMainWindow` 內建的底部狀態列，用 `showMessage()` 顯示訊息

---

## 8. 幾個小技巧（被問到要會解釋）

### (1) `addItem(顯示文字, 隱藏資料)`

```cpp
m_sortCombo->addItem("折扣幅度", "Savings");
...
q.sortBy = m_sortCombo->currentData().toString();   // 拿到 "Savings"
```

畫面顯示中文，但 API 只認得英文。每個選項可以多藏一個資料，用 `currentData()` 取出來。商店下拉選單也一樣：顯示「Steam」，藏的是 `"1"`。

### (2) 表格數字排序：`NumberItem`

表格預設用**文字**排序，`"$9.99"` 會排在 `"$10.00"` 後面（因為 `'9' > '1'`）。所以寫了一個子類別，畫面顯示文字，另外藏一個數字，覆寫 `operator<` 改成比數字。

### (3) `Qt::UserRole`：在格子裡偷藏資料

使用者點欄位標題排序後，第 0 列就不一定是 `m_deals[0]` 了。所以填表時，在名稱格藏了「我是第幾筆」：

```cpp
titleItem->setData(Qt::UserRole, i);              // 填表時藏
item->data(Qt::UserRole).toInt();                 // 點選時取出
```

### (4) 取消舊請求

快速連按搜尋時，舊請求可能**比新請求晚回來**，把畫面蓋成舊資料。所以新搜尋開始前先 `m_dealsReply->abort()`。被取消的請求也會發 `finished`，但錯誤碼是 `OperationCanceledError`，`checkReply` 會直接忽略。

`QPointer` 是「物件被刪掉時會自動變成 nullptr」的指標，所以 `if (m_dealsReply)` 可以安全判斷它還在不在。

### (5) 圖片快取與「點太快」問題

- `m_thumbCache`：下載過的圖存在 `QHash` 裡，下次點同一筆就直接拿，不用再下載
- `m_currentThumb`：圖片還沒下載完時，使用者可能已經點到別筆了。圖片回來時先比對「這還是現在要的圖嗎？」，不是就不顯示，避免 A 遊戲配上 B 的圖

### (6) `reply->deleteLater()`

`get()` 產生的 `reply` 是 Qt 幫你 `new` 的，用完要釋放。`deleteLater()` 的意思是「等這段程式跑完、回到事件迴圈後再刪」，所以呼叫之後還能繼續用 `reply` 讀資料。寫在 lambda 第一行，就不會忘記。

### (7) 轉址連結

CheapShark 免費使用的條件，是把使用者導去商店時要經過它的連結（`/redirect?dealID=...`），所以「前往商店」不是直接開 Steam 網址。

---

## 9. CMakeLists.txt 改了什麼

```cmake
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets Network)   # 多了 Network

set(PROJECT_SOURCES
        main.cpp
        steam_viewer.cpp
        steam_viewer.h
        cheapsharkclient.cpp      # 新增
        cheapsharkclient.h        # 新增
)

target_link_libraries(Steam_discount_viewer PRIVATE
    Qt${QT_VERSION_MAJOR}::Widgets
    Qt${QT_VERSION_MAJOR}::Network                                        # 新增
)
```

`QNetworkAccessManager`、`QNetworkReply` 都在 **Network 模組**裡，跟 BuiltinDialog 要加 `PrintSupport` 才能用印表機對話盒是一樣的道理。qmake 的寫法是 `QT += network`。

---

## 10. 跟上課學過的對照

| 上課學過的 | 在這個專案的哪裡 |
| --- | --- |
| 訊號與槽 | 按鈕 → 槽；`reply` 的 `finished` → lambda；client 的 `dealsReady` → 主視窗槽 |
| `Q_OBJECT` + moc | `CheapSharkClient` 要自己定義 `signals`，所以要繼承 `QObject` 並加 `Q_OBJECT` |
| 物件樹（parent） | `new CheapSharkClient(this)`、`new QNetworkAccessManager(this)`，視窗關閉時自動釋放 |
| 前置宣告 | `.h` 開頭的 `class QLineEdit;` 等 |
| Layout 嵌套 + 彈簧 | `setupUi()`，分頁列左右各一個 `addStretch()` |
| `QString::number`、轉型 | `toNumber()`、`.arg(價格, 0, 'f', 2)` |
| 事件迴圈 `exec()` | 非同步能成立的原因：等待期間事件迴圈照常運作 |

新出現的寫法：

- **新式 connect** `connect(物件, &類別::訊號, 接收者, &類別::槽)`：和 `SIGNAL()/SLOT()` 效果一樣，但打錯字時**編譯就會報錯**，舊式要到執行時才會在輸出視窗看到警告
- **lambda**：見第 4 節

---

## 11. 自己動手實驗（最快理解的方法）

1. **用瀏覽器看原始資料**：把第 2 節的網址貼到瀏覽器，再試著改參數（`pageSize=5`、`upperPrice=10`），看結果怎麼變
2. **印出程式實際送出的網址**：在 `fetchDeals()` 的 `url.setQuery(q);` 下面加一行

   ```cpp
   qDebug() << "送出請求：" << url.toString();
   ```

   執行後在 Qt Creator 下方的「應用程式輸出」就看得到，可以複製到瀏覽器對照
3. **觀察非同步**：在 `requestPage()` 最後和 `onDealsReady()` 開頭各加一行 `qDebug() << "...";`，你會看到 `requestPage` 的那行**先印出來**，過一下子才印 `onDealsReady` 的那行
4. **故意弄壞**：把 `API_BASE` 的網址改錯一個字，看狀態列出現什麼錯誤訊息（記得改回來）

---

## 12. 常見問題

| 狀況 | 可能原因 / 解法 |
| --- | --- |
| 編譯錯誤：找不到 `QNetworkAccessManager` | CMake 沒有重新跑，在 Qt Creator 選「建置 → 執行 CMake」 |
| 狀態列顯示 SSL / TLS 相關錯誤 | 在 `main()` 加 `qDebug() << QSslSocket::supportsSsl();` 檢查，若是 false 需要確認 Qt 的 TLS 外掛有沒有安裝 |
| 「請求太頻繁」 | CheapShark 有流量限制，等它顯示的秒數後再試，不要狂按 |
| 價格是美元 | CheapShark 只提供美元，台幣要等之後串 Steam API（`cc=tw`） |
| 搜尋中文名稱找不到 | CheapShark 只有英文名稱 |

---

## 13. 口試可能被問的問題

1. **為什麼不能在送出請求的下一行直接讀資料？** → 網路要時間，同步等待會卡住事件迴圈，畫面凍結。Qt 用 `finished` 訊號在資料到了之後通知，這叫非同步
2. **`deleteLater()` 和 `delete` 差在哪？** → `deleteLater()` 等回到事件迴圈才刪，目前這段程式還能安全使用該物件
3. **為什麼要把 API 程式拆成另一個類別？** → 關注點分離：介面不用知道網址和 JSON 格式，之後換 API 或加 API 都比較容易
4. **快速連按搜尋會怎樣？** → 會先 `abort()` 舊請求，避免舊資料晚到、蓋掉新結果
5. **JSON 的陣列和物件在 Qt 怎麼處理？** → `QJsonArray` / `QJsonObject`，`fromJson()` 解析，`["名稱"]` 取值
6. **新式 connect 和 `SIGNAL()/SLOT()` 有什麼不同？** → 新式在編譯時檢查，打錯會直接報錯；而且可以接 lambda
