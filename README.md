# Oto-map Send

DAW の各トラックに挿すと、そのトラックの定位・ステレオ幅・位相・帯域ごとのレベルを
[Oto-map（音の配置マップ）](https://lonegem.github.io/Oto-nap/oto-no-haichi-map.html) に送る AU / VST3 プラグインです。

- 音はそのまま通します（音を加工しません）。
- 送るのは解析した数値だけで、音声は送りません。
- 通信はこのパソコンの中（`http://127.0.0.1:47310`）だけです。
- つながれるのは Oto-map のページだけで、さらにプラグインの画面に出る**接続コード**（8文字）が必要です。ほかのウェブサイトからは、解析の数値を読むことも、パンや音量を動かすこともできません。コードを何度も間違えると、しばらく接続を止めます。コードは「新しいコード」で作り直せます（つながっているページは切断されます）。

## インストール（Mac）

ターミナルに貼り付けて実行します。

```sh
mkdir -p ~/Library/Audio/Plug-Ins/Components && curl -L -o /tmp/oms.zip https://github.com/LoneGem/Oto-map-send/releases/download/latest/Oto-map-Send-AU-mac.zip && unzip -o /tmp/oms.zip -d ~/Library/Audio/Plug-Ins/Components/ && killall -9 AudioComponentRegistrar; echo done
```

そのあと DAW を起動し直すと、エフェクトの一覧に「LoneGem → Oto-map Send」が出ます。

## 使い方

1. 見たいトラックごとに Oto-map Send をインサートで挿す（ポストフェーダーの位置がおすすめ）。
2. プラグインの画面で名前を入れる（例: Kick, Bass, Vocal）。DAW がトラック名を教えてくれる場合は自動で入ります。系統（色）は名前から自動で決まり、手で選ぶこともできます。
3. ブラウザで Oto-map を開き、「プラグイン受信」を押して、プラグインの画面の接続コードを入れる（初回だけ。ブラウザが覚えます）。
4. 音の位置は Oto-map から動かせます（3D で点をつかんで左右＝パン、手前／奥＝音量。2D の定位マップのドラッグや、各トラックのスライダーでも可）。プラグインの Pan が動き、DAW の音そのものが動きます。DAW 側のパンはセンターにしておいてください。モノラルのトラックでもステレオに振れます。

## 仕組み

同じ DAW の中のすべてのインスタンスが 1 つのハブを共有し、
`http://127.0.0.1:47310/stream` から Server-Sent Events で 1 秒に 20 回、全トラックの解析結果を JSON で配信します。
ビルドは GitHub Actions（`.github/workflows/build-mac.yml`）で行い、`latest` リリースに置かれます。

## 自分でビルドする

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target OtoMapSend_AU
```
