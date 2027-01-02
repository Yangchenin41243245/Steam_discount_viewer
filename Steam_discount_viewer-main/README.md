# 多平台打折遊戲搜尋 —— 專案講解(此branch為測試用)

## 新增功能：同一款遊戲各平台比價

1. 啟動程式（商店預設為「全部商店」，也可以自己篩選）。
2. 在「搜尋結果」或「願望清單」選取一款遊戲。
3. 按右側「各平台比價」。
4. 比價視窗會顯示所有目前有報價的商店，依售價由低到高排列。
   - 商店、原價、目前售價、折扣幅度、與最低價的價差。
   - 最低價會以綠色標示，同價最低則會一起標示。
   - 若 Steam 有報價，會顯示改買最便宜商店可以省多少。
   - 選取一列按「前往選取商店」或雙擊該列即可打開購買頁面。
   - 「重新查詢」可更新資料；網路失敗或沒有報價會顯示提示。
5. 比價不需要 IsThereAnyDeal API Key，也不受主畫面的商店、只顯示特價等篩選條件限制。

**注意：** 使用 CheapShark 的 PC 數位商店報價（USD），不是所有商店、主機平台或遊戲啟動器。商店名稱會由 API 取得；遊戲未上架時不會出現該店的價格。台灣實付價格、啟動平台、版本與購買區域限制請以商店頁面為準。

### 比價程式架構

- `steam_viewer.h/.cpp`：按鈕、選取遊戲與比價視窗入口。
- `cheapsharkclient.h/.cpp`：以 CheapShark 的 `gameID` 查詢 `GET /games?ids=<gameID>`，使用該遊戲的 `deals` 陣列，而不是用名稱搜尋相似遊戲。每家商店保留最低報價，依售價排序。
- `pricecomparisondialog.h/.cpp`：顯示報價、處理重新整理與購買連結。各視窗依請求編號接收結果，避免把不同遊戲的資料顯示到錯誤視窗。
- 轉址沿用原本 `CheapSharkClient::redirectUrl()`，API 文件：https://apidocs.cheapshark.com/
- 原本的願望清單、價格歷史與預告片功能沒有改變。

### 本機測試

原專案仍可使用 Qt Creator 開啟 `CMakeLists.txt`，選取已安裝 Widgets、Network、Charts、Multimedia、MultimediaWidgets 的 Qt Kit 後建置執行。

若要執行新增的離線 JSON 測試，可在具有 Qt 開發套件的環境執行：

```bash
cmake -S . -B build-test -DBUILD_COMPARISON_TESTS=ON
cmake --build build-test --target comparison_test --config Debug
ctest --test-dir build-test -C Debug --output-on-failure
```

測試包含同一款遊戲識別、重複商店取最低、價格排序、同價最低、原價與免費遊戲、空資料、缺少遊戲 ID、錯誤 JSON 與不合法價格或連結。

手動檢查：
- 從搜尋結果與願望清單各開啟比價；選擇無 Steam AppID 的遊戲也應能比價。
- 開啟兩款不同遊戲的比價視窗，確認不會互相顯示錯誤資料。
- 點擊欄位排序、選取價格後開啟商店，確認連結對應所選列。
- 斷網後重新查詢，確認顯示錯誤而非 0 元；恢復網路後可重試。

--- 


---

## 1. 本專案的目的？

使用者在視窗上選好條件（商店、價格上限、好評率……），按下「搜尋」，程式就去 **CheapShark 網站**拿到目前打折的遊戲，顯示成表格。點一列可以看詳情和縮圖，雙擊可以開瀏覽器去商店頁面。

看中的遊戲可以加入**願望清單**，清單會存成本機的 JSON 檔，下次開啟還在，並且會自動查詢各家商店目前的最低價。

選一款遊戲按「📈 價格歷史」，會另外開一個視窗，用 **IsThereAnyDeal API** 的資料畫出這款遊戲在 Steam 上的價格變化圖。

按「🎬 觀看預告片」則會開啟播放器，直接串流播放 Steam 商店頁上的預告片（不需要 API key）。

---

## 2. API、HTTP、JSON

### 網址的組成

```
https://www.cheapshark.com/api/1.0/deals ? storeID=1 & pageSize=2 & onSale=1
└────────── 要問哪個服務 ──────────────┘   └──────── 參數（問題的條件）────────┘
```

- `?` 後面是參數，每個參數是 `名稱=值`，用 `&` 隔開
- 這個網址的意思就是：「給我 Steam（storeID=1）上特價中（onSale=1）的遊戲，一次 2 筆（pageSize=2）」
- 程式裡的 `DealQuery` 就是把畫面上的條件，變成這些參數（見 `CheapSharkClient::fetchDeals`）

### HTTP：問與答的規則

| 部分 | 內容 | 我們用來做什麼 |
| --- | --- | --- |
| 狀態碼 | `200` 成功、`404` 找不到、`429` 太頻繁 | 判斷有沒有成功（`checkReply`） |
| 標頭 (Header) | 一些附加資訊 | 讀 `X-Total-Page-Count` 得到總頁數 |
| 內容 (Body) | 真正的資料 | 讀出 JSON |

本專案只使用 **GET** 請求。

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
├─ wishlist.h / .cpp        願望清單：讀寫本機 JSON 檔、加入 / 移除 / 更新價格
├─ itadclient.h / .cpp      和 IsThereAnyDeal 溝通：查遊戲 ID、抓價格歷史、讀寫 API key
├─ pricehistorydialog.h / .cpp 價格歷史圖表視窗（Qt Charts）
├─ steamclient.h / .cpp     和 Steam 商店溝通：查預告片清單
├─ trailerdialog.h / .cpp   預告片播放器視窗（Qt Multimedia）
└─ CMakeLists.txt           加入了 Network、Charts、Multimedia 模組和上面所有檔案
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

`WishlistStore` 也是同樣的分工：只管資料和檔案，資料變了就 `emit changed()`，怎麼重畫是主視窗的事。

## 4. 完整流程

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

## 5. JSON 解析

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

## 5.1 願望清單：把 JSON 寫進檔案

上一節是「讀」別人給的 JSON，願望清單則是我們自己「寫」JSON 存到硬碟，下次開啟再讀回來。

### 檔案在哪裡？

```
C:\Users\<使用者>\AppData\Roaming\Steam_discount_viewer\wishlist.json
```

由 `QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)` 決定，資料夾名稱來自 `main.cpp` 裡的 `setApplicationName()`。

### 檔案內容

```json
{
    "version": 1,
    "items": [
        {
            "gameID": "128",
            "title": "BioShock",
            "storeID": "27",
            "dealID": "sih7CO1q...",
            "salePrice": 3.92,
            "normalPrice": 19.99,
            "savings": 80.39,
            "lowestEver": 3.5,
            "priceWhenAdded": 19.99,
            "addedAt": "2026-12-16T15:58:29",
            "lastChecked": "2026-12-16T15:58:30",
            "steamAppID": "7670",
            "thumb": "https://..."
        }
    ]
}
```

- 用 **`gameID`** 判斷是不是同一款遊戲，而不是 `dealID`：`dealID` 是「某家商店的某次優惠」，換商店或優惠結束都會變
- 最外層多包一層 `version`，之後改格式時可以分辨新舊檔案
- 時間用 ISO 8601 文字存，用記事本打開也看得懂

### 寫入 JSON（和讀取剛好反過來）

```cpp
QJsonObject o;
o["title"]     = item.title;          // 寫入：obj["名稱"] = 值
o["salePrice"] = item.salePrice;

QJsonArray arr;
arr.append(o);

QJsonObject root;
root["version"] = 1;
root["items"]   = arr;

QSaveFile file(path);
file.open(QIODevice::WriteOnly);
file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));   // Indented = 有縮排
file.commit();
```

- **`QSaveFile`** 會先寫到暫存檔，`commit()` 時才換掉舊檔。寫到一半當機，舊檔也不會壞
- 讀檔時如果 JSON 格式錯誤，會先把壞掉的檔案備份成 `wishlist.json.bak`，再用空清單開始，避免把使用者的資料蓋掉
- 每次加入 / 移除 / 更新價格後**立刻存檔**

### 更新價格：`/games?ids=`

```
https://www.cheapshark.com/api/1.0/games?ids=128,612
```

回傳的最外層是 `{ }`，**名稱就是 gameID**，所以要用迭代器一個一個看：

```cpp
const QJsonObject root = QJsonDocument::fromJson(raw).object();
for (auto it = root.begin(); it != root.end(); ++it) {
    QString gameID = it.key();                    // "128"
    QJsonObject game = it.value().toObject();     // { "info": ..., "deals": [ ... ] }
}
```

- `deals` 陣列是各家商店的價格，程式從中挑出最便宜的一家
- API 一次最多 25 個 id，超過時 `fetchGames` 會拆成多個請求，全部回來後才 `emit gamesReady` 一次
- 程式啟動時會自動更新一次，也可以按「願望清單」分頁的「更新價格」

### 介面

- 搜尋結果和願望清單是左側的兩個分頁（`QTabWidget`），右側詳情共用
- 右側的「☆ 加入願望清單 / ★ 從願望清單移除」按鈕會依狀態切換
- 搜尋結果表格的 ★ 欄表示這款已經在清單裡
- 願望清單表格裡，比加入時便宜的價格會顯示為綠色，達到歷史最低價時會加粗

---

## 5.2 價格歷史：IsThereAnyDeal API + Qt Charts

CheapShark 只有「目前價格」和一個「歷史最低價」，畫不出價格變化，所以價格歷史改用 [IsThereAnyDeal](https://isthereanydeal.com/) 的 API。

### API key

IsThereAnyDeal 需要 API key（到 <https://isthereanydeal.com/apps/my/> 申請）。

- **key 不寫在程式碼裡**，否則一 commit 就公開在 GitHub 上了
- 第一次按「價格歷史」時程式會請你輸入，之後也可以從選單「設定 → IsThereAnyDeal API Key」修改
- key 存在 `C:\Users\<使用者>\AppData\Roaming\Steam_discount_viewer\settings.json`
- 送請求時 key 放在 HTTP 標頭 `ITAD-API-Key`，不放在網址裡

### 兩個請求接力

```
① GET /games/lookup/v1?appid=1145360
   → { "found": true, "game": { "id": "018d937f-33f0-...", "title": "Hades" } }

② GET /games/history/v2?id=018d937f-33f0-...&country=US&shops=61&since=2000-01-01T00:00:00Z
   → [ { "timestamp": "2026-11-24T19:17:46+01:00",
         "shop": { "id": 61, "name": "Steam" },
         "deal": { "price": { "amount": 6.24, "currency": "USD" },
                   "regular": { "amount": 24.99, "currency": "USD" }, "cut": 75 } }, ... ]
```

- ① 把 Steam AppID 換成 IsThereAnyDeal 自己的遊戲 ID。查過的會記在 `m_idCache`，同一款遊戲不會重複查
- ② 的請求寫在 ① 的 lambda 裡面，① 回來才送 ②
- `shops=61` 代表只要 Steam；`country=US` 拿美金價格（改成 `TW` 就是台幣）
- **不帶 `since` 的話只會回傳最近 3 個月**，所以程式一定會帶上
- 不管選哪個時間範圍，程式都抓全部紀錄再自己裁切（`clipToRange`）：範圍一開始的價格是更早以前變的，只抓範圍內的紀錄會漏掉它
- 回傳順序是新的在前，程式用 `std::sort` 排成舊的在前，方便畫圖
- `deal` 是 `null` 時代表商店下架了，畫圖時線會在這裡斷開

### 請求編號

`ItadClient` 是整個程式共用的，可能同時開好幾個圖表視窗，使用者也可能快速切換時間範圍。所以 `fetchSteamHistory()` 會回傳一個**請求編號**，結果的訊號也會帶上同一個編號，每個視窗只處理自己最後一次送出的那個請求，跟 `m_currentThumb` 防止「A 遊戲配 B 的圖」是同一個概念。

### 畫成階梯線

API 給的是「價格**變動**紀錄」，不是每天一筆。11/24 變成 $6.24、12/01 變回 $24.99，代表這段期間一直是 $6.24。直接把點連起來的話，兩點之間會變成斜線，所以每遇到新價格，先用舊價格在同一個時間點多放一個點：

```
$24.99 ─────┐           ┌──────
            │           │
$6.24       └───────────┘
          11/24       12/01
```

### Qt Charts 結構

```
QChartView（元件，放進 Layout）
└─ QChart
   ├─ QLineSeries（售價：綠色實線；原價：灰色虛線）
   ├─ QDateTimeAxis（X 軸，值是「從 1970/1/1 起的毫秒數」）
   └─ QValueAxis（Y 軸，setLabelFormat("$%.2f")、applyNiceNumbers() 讓刻度整齊）
```

- 視窗用 `show()` 開啟（非強制回應），開著時主視窗照常可以操作。設定 `WA_DeleteOnClose` 後，關閉時會自動 delete
- 依 IsThereAnyDeal 的使用條款，視窗下方會註明資料來源並附上連結

---

## 5.3 預告片：Steam 商店 + Qt Multimedia

```
GET https://store.steampowered.com/api/appdetails?appids=1145360&filters=movies
→ { "1145360": { "success": true,
                 "data": { "movies": [ { "name": "Hades - v1.0 Launch Trailer",
                                         "hls_h264": "https://.../hls_264_master.m3u8", ... } ] } } }
```

- 不需要 API key，但這是 Steam 商店網頁自己用的端點，**沒有正式文件、格式可能會變，也有流量限制**。所以按下按鈕才查，查過的記在 `m_cache`
- 影片是**串流**：`.m3u8` 是一份清單，列出一小段一小段的影片，播放器邊下載邊播。Steam 同時提供 HLS 和 DASH 兩種格式，Qt 打不開 DASH，所以用 HLS（`hls_h264`）

```
QMediaPlayer（下載、解碼、控制進度）
├─ setVideoOutput → QVideoWidget（畫面，放進 Layout）
└─ setAudioOutput → QAudioOutput（聲音，沒設定就沒有聲音）
```

- `setSource()`、`play()` 都是馬上回傳，載入好、播完、出錯都用訊號通知
- 拖曳進度條時只更新時間文字，**放開才跳轉**，因為串流每跳一次都要重新下載
- 快捷鍵：空白鍵 播放／暫停、←→ 倒退／快轉 5 秒、F 或雙擊畫面 全螢幕、Esc 離開全螢幕／關閉
- 無法播放時，可以按「在 Steam 開啟」改用瀏覽器看

---

## 6. 介面版面

```
QMainWindow
└─ centralWidget（QWidget）
   └─ QVBoxLayout mainLayout（由上到下）
      ├─ QGroupBox「搜尋條件」
      │   └─ QGridLayout（3 列 × 6 欄：標籤 + 輸入元件）
      └─ QSplitter（左右可拖曳）
          ├─ QTabWidget（分頁）
          │   ├─「搜尋結果」QVBoxLayout
          │   │   ├─ QTableWidget（結果表格）
          │   │   └─ QHBoxLayout（彈簧 + 上一頁 + 頁數 + 下一頁 + 彈簧）
          │   └─「願望清單」QVBoxLayout
          │       ├─ QTableWidget（願望清單表格）
          │       └─ QHBoxLayout（上次更新時間 + 彈簧 + 更新價格）
          └─ QGroupBox「詳細資訊」
              └─ QVBoxLayout（縮圖 / 文字 / 願望清單按鈕 / 價格歷史按鈕 / 預告片按鈕 / 前往商店按鈕）
```

- 跟 DialogExample 一樣是 **Layout 嵌套**，只是多了兩個新元件：
  - `QGroupBox`：有標題的外框
  - `QSplitter`：中間有一條可以拖曳的分隔線
- `QMainWindow` 不能直接 `setLayout`，要先做一個空的 `QWidget`，Layout 套在它身上，再 `setCentralWidget`
- `statusBar()` 是 `QMainWindow` 內建的底部狀態列，用 `showMessage()` 顯示訊息

---

## 7. 重點

### (1) `addItem(顯示文字, 隱藏資料)`

```cpp
m_sortCombo->addItem("折扣幅度", "Savings");
...
q.sortBy = m_sortCombo->currentData().toString();   // 拿到 "Savings"
```

畫面顯示中文，但 API 只認得英文。每個選項可以多藏一個資料，用 `currentData()` 取出來。商店下拉選單也一樣：顯示「Steam」，藏的是 `"1"`。

### (2) 表格數字排序：`NumberItem`

表格預設用**文字**排序，`"$9.99"` 會排在 `"$10.00"` 後面（因為 `'9' > '1'`）。所以寫了一個子類別，畫面顯示文字，另外藏一個數字，覆寫 `operator<` 改成比數字。

另外，`setSortingEnabled(true)` 會**立刻依目前的排序欄重排一次**，而 Qt 預設的排序欄是第 0 欄（遊戲名稱）、Z→A。如果直接打開排序，API 依「排序」下拉選單排好的順序就會被打亂。所以填完資料後要先清掉排序欄：

```cpp
m_table->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);   // -1 = 不依任何欄排序
m_table->setSortingEnabled(true);
```

這樣表格會維持 API 給的順序，使用者點欄位標題時才在這一頁裡重新排序；換頁或重新搜尋時，又會回到 API 的順序。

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

## 8. CMakeLists.txt 為此專案修改的部分

```cmake
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets Network Charts Multimedia MultimediaWidgets)   # Widgets 以外的都是新增的

set(PROJECT_SOURCES
        main.cpp
        steam_viewer.cpp
        steam_viewer.h
        cheapsharkclient.cpp      # 新增
        cheapsharkclient.h        # 新增
        wishlist.cpp              # 新增（願望清單）
        wishlist.h                # 新增
        itadclient.cpp            # 新增（IsThereAnyDeal）
        itadclient.h
        pricehistorydialog.cpp    # 新增（價格歷史圖表）
        pricehistorydialog.h
        steamclient.cpp           # 新增（Steam 商店）
        steamclient.h
        trailerdialog.cpp         # 新增（預告片播放器）
        trailerdialog.h
)

target_link_libraries(Steam_discount_viewer PRIVATE
    Qt${QT_VERSION_MAJOR}::Widgets
    Qt${QT_VERSION_MAJOR}::Network                                        # 新增
    Qt${QT_VERSION_MAJOR}::Charts                                         # 新增（價格歷史圖表）
    Qt${QT_VERSION_MAJOR}::Multimedia                                     # 新增（預告片播放）
    Qt${QT_VERSION_MAJOR}::MultimediaWidgets                              # 新增（QVideoWidget）
)
```

`QNetworkAccessManager`、`QNetworkReply` 都在 **Network 模組**裡，跟 BuiltinDialog 要加 `PrintSupport` 才能用印表機對話盒是一樣的道理。qmake 的寫法是 `QT += network`。

---

## 9. 跟課程內容的對照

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

## 10. 常見問題

| 狀況 | 可能原因 / 解法 |
| --- | --- |
| 編譯錯誤：找不到 `QNetworkAccessManager` | CMake 沒有重新跑，在 Qt Creator 選「建置 → 執行 CMake」 |
| 狀態列顯示 SSL / TLS 相關錯誤 | 在 `main()` 加 `qDebug() << QSslSocket::supportsSsl();` 檢查，若是 false 需要確認 Qt 的 TLS 外掛有沒有安裝 |
| 「請求太頻繁」 | CheapShark 有流量限制，等它顯示的秒數後再試，不要狂按 |
| CMake 錯誤：找不到 `Qt6Multimedia` | 用 Qt Maintenance Tool 安裝「Qt Multimedia」模組 |
| 打包後的程式無法播放預告片 | 重新執行 `windeployqt`，把多媒體的 DLL 和 `multimedia` 外掛一起複製過去 |
| 價格是美元 | CheapShark 只提供美元，台幣要等之後串 Steam API（`cc=tw`） |
| 搜尋中文名稱找不到 | CheapShark 只有英文名稱 |


