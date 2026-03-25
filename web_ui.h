#ifndef WEB_UI_H
#define WEB_UI_H

const char* html_page = R"=====(
<!DOCTYPE html>
<html lang="ja">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0, maximum-scale=1.0, user-scalable=no">
    <title>水耕栽培コントローラー</title>
    <style>
        :root {
            --bg-color: #121212;
            --surface-color: #1e1e1e;
            --primary-color: #bb86fc;
            --secondary-color: #03dac6;
            --error-color: #cf6679;
            --text-color: #e0e0e0;
            --text-muted: #9e9e9e;
            --success-color: #4caf50;
            --warning-color: #ff9800;
        }

        * {
            box-sizing: border-box;
            margin: 0;
            padding: 0;
            user-select: none;
            -webkit-tap-highlight-color: transparent;
        }

        body {
            font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, Helvetica, Arial, sans-serif;
            background-color: var(--bg-color);
            color: var(--text-color);
            line-height: 1.6;
            padding: 16px;
        }

        .time-display {
            font-size: 14px;
            color: var(--text-muted);
        }

        .card {
            background-color: var(--surface-color);
            border-radius: 16px;
            padding: 20px;
            margin-bottom: 16px;
            box-shadow: 0 4px 6px rgba(0,0,0,0.3);
            border: 1px solid #333;
        }

        .card.ok {
            border: 2px solid var(--success-color);
            background-color: rgba(76, 175, 80, 0.05);
        }

        .card.warning {
            border: 2px solid var(--warning-color);
            background-color: rgba(255, 152, 0, 0.05);
        }

        .card.error {
            border: 2px solid var(--error-color);
            background-color: rgba(207, 102, 121, 0.1);
            animation: pulse-red 2s infinite;
        }

        @keyframes pulse-red {
            0% { box-shadow: 0 0 0 0 rgba(207, 102, 121, 0.4); }
            70% { box-shadow: 0 0 0 10px rgba(207, 102, 121, 0); }
            100% { box-shadow: 0 0 0 0 rgba(207, 102, 121, 0); }
        }

        .card-header {
            display: flex;
            justify-content: space-between;
            align-items: center;
            margin-bottom: 12px;
        }

        .card-title {
            font-size: 20px;
            font-weight: bold;
        }

        .val-row {
            display: flex;
            justify-content: space-between;
            align-items: center;
        }

        .val-text {
            font-size: 18px;
            font-weight: 600;
            display: flex;
            align-items: center;
            gap: 8px;
        }

        .val-text.warning { color: var(--warning-color); }
        .val-text.error { color: var(--error-color); }

        .btn-reset {
            background-color: transparent;
            border: 1px solid var(--text-muted);
            color: var(--text-color);
            border-radius: 50%;
            width: 44px;
            height: 44px;
            font-size: 24px;
            display: flex;
            justify-content: center;
            align-items: center;
            cursor: pointer;
            transition: transform 0.1s, background-color 0.2s;
        }

        .btn-reset:active {
            transform: scale(0.9);
            background-color: rgba(255,255,255,0.1);
        }

        #loading {
            text-align: center;
            padding: 40px;
            color: var(--text-muted);
        }

        #error-banner {
            display: none;
            background-color: var(--error-color);
            color: #fff;
            padding: 12px;
            border-radius: 8px;
            text-align: center;
            margin-bottom: 16px;
            font-weight: bold;
        }
    </style>
</head>
<body>

    <div id="error-banner">通信エラー: サーバーに接続できません</div>

    <div style="text-align: right; margin-bottom: 16px;">
        <div class="time-display" id="system-time">現在時刻: --:--</div>
    </div>

    <div id="pots-container">
        <div id="loading">データを読み込み中...</div>
    </div>

    <script>
        let isFetching = false;

        async function fetchState() {
            if(isFetching) return;
            isFetching = true;
            try {
                const response = await fetch('/api/state');
                if(!response.ok) throw new Error('Network response was not ok');
                const data = await response.json();
                
                document.getElementById('error-banner').style.display = 'none';
                updateUI(data);
            } catch (error) {
                console.error('Fetch error:', error);
                document.getElementById('error-banner').style.display = 'block';
            } finally {
                isFetching = false;
            }
        }

        function updateUI(data) {
            // 時間の更新
            document.getElementById('system-time').innerText = "現在時刻: " + (data.time || "--:--");
            
            // ポットの更新
            const container = document.getElementById('pots-container');
            if(data.pots && data.pots.length > 0) {
                let html = '';
                data.pots.forEach(pot => {
                    const isWaterLow = !pot.water_ok;
                    const minutes = pot.minutes_since_change;
                    
                    const d = Math.floor(minutes / 1440);
                    const h = Math.floor((minutes % 1440) / 60);
                    const m = minutes % 60;
                    
                    let timeStr = "";
                    if(d > 0) timeStr += d + "日 ";
                    if(h > 0 || d > 0) timeStr += h + "時間 ";
                    timeStr += m + "分";

                    const isTimeWarning = minutes >= 10080; // 1週間 = 10080分
                    const isTimeNear = minutes >= 7200; // 5日 = 7200分
                    
                    let cardClass = "ok";
                    if (isWaterLow || isTimeWarning) {
                        cardClass = "error";
                    } else if (isTimeNear) {
                        cardClass = "warning";
                    }

                    const topIcon = isWaterLow ? '⚠️ 水不足' : '💧 OK';
                    const timeClass = isTimeWarning ? 'error' : (isTimeNear ? 'warning' : '');

                    html += `
                        <div class="card ${cardClass}">
                            <div class="card-header">
                                <div class="card-title">${pot.name}</div>
                                <div style="font-weight:bold; color:var(--${isWaterLow ? 'error' : 'success'}-color)">
                                    ${topIcon}
                                </div>
                            </div>
                            <div class="val-row">
                                <span class="val-text ${timeClass}">
                                    ⏱️ ${timeStr}
                                </span>
                                <button class="btn-reset" onclick="resetWater(${pot.id})" title="水交換をリセット">↻</button>
                            </div>
                        </div>
                    `;
                });
                container.innerHTML = html;
            } else {
                container.innerHTML = '<div id="loading">ポットの設定がありません</div>';
            }
        }

        async function resetWater(potId) {
            if(!confirm("水交換からの日数をリセットしますか？")) return;
            try {
                const response = await fetch('/api/reset', {
                    method: 'POST',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify({ id: potId })
                });
                fetchState();
            } catch (error) {
                console.error(error);
                alert("リセットに失敗しました");
            }
        }

        // 初期読み込み & 定期更新 (5秒)
        fetchState();
        setInterval(fetchState, 5000);
    </script>
</body>
</html>
)=====";

#endif
