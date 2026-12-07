(function () {
  'use strict';
  var current = null, page = 0, nextDraw = 0, localError = false, editing = false, stopped = false, inFlight = false, screenSignature = '', stateEpoch = 0, preferencesSaving = false;
  var token = document.querySelector('meta[name="session-token"]').getAttribute('content');
  var refreshSubmitting = false, refreshError = '';
  function el(id) { return document.getElementById(id); }
  function text(node, value) { if (node.textContent === String(value)) return; while (node.firstChild) node.removeChild(node.firstChild); node.appendChild(document.createTextNode(String(value))); }
  function escape(value) { return String(value == null ? '' : value).replace(/[&<>"']/g, function (c) { return {'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]; }); }
  function number(value) { return typeof value === 'number' && isFinite(value); }
  function price(value) { return number(value) ? value.toFixed(3) : '—'; }
  function change(value) { return number(value) ? (value > 0 ? '+' : '') + value.toFixed(2) + '%' : '—'; }
  function direction(row) { return !number(row.changePercent) ? 'unknown' : row.changePercent > 0 ? 'up' : row.changePercent < 0 ? 'down' : 'flat'; }
  function quoteNote(row) { if (current.mode === 'demo') return ''; var notes = []; if (!number(row.price)) notes.push('等待开盘报价'); if (row.olderQuote) notes.push('较早报价'); if (row.referencePending) notes.push('涨幅待更新'); if (row.error) notes.push(row.error); return notes.join(' · '); }
  function pageQuoteTime(items) {
    if (current.mode === 'demo') return '示例报价 · 非实时行情';
    var earliest = null, different = false, waiting = 0, stamp = '';
    for (var i = 0; i < items.length; i++) {
      var row = items[i];
      if (!number(row.price) || !row.quoteTime || !number(row.quotedAt)) { waiting++; continue; }
      if (stamp && stamp !== row.quoteTime) different = true;
      stamp = row.quoteTime;
      if (!earliest || row.quotedAt < earliest.quotedAt) earliest = row;
    }
    if (!earliest) return '等待开盘报价';
    return (different ? '本页最早行情 ' : '行情时间 ') + earliest.quoteTime + (waiting ? ' · ' + waiting + '只待报价' : '');
  }
  function sessionLabel() {
    var phase = current.market.tradingPhase || current.market.phase;
    var names = {regular:'盘中',demo:'盘中',pre_market:'盘前',post_market:'盘后',overnight:'夜盘',maintenance:'暂停',closed:'休市',closing:'休市',schedule_unconfirmed:'待确认'};
    return names[phase] || '状态未知';
  }
  function timerNow() { return window.performance && typeof window.performance.now === 'function' ? window.performance.now() : Date.now(); }
  function displayActive() { var phase = current && current.market && current.market.phase; return current && (current.mode === 'demo' || phase === 'regular'); }
  function manualBusy() { var manual = current && current.manualRefresh; return refreshSubmitting || manual && (manual.phase === 'queued' || manual.phase === 'running'); }
  function countdownText() {
    if (localError) return '等待本地行情';
    if (manualBusy()) return '正在获取报价';
    if (!displayActive()) return current && current.market && current.market.phase === 'closing' ? '正在保存收盘价' : '刷新已暂停';
    var seconds = Math.max(0, Math.ceil((nextDraw - timerNow()) / 1000));
    return '刷新倒计时 ' + seconds + '秒';
  }
  function updateCountdown(message) {
    var prefix = '刷新倒计时 ', active = message.indexOf(prefix) === 0;
    text(el('refresh-caption'), active ? prefix : message);
    text(el('interval'), active ? message.slice(prefix.length) : '');
  }
  function pageSize() { return current.settings.pageSize; }
  function viewport() {
    return {width:window.innerWidth || document.documentElement.clientWidth || 1072,height:window.innerHeight || document.documentElement.clientHeight || 1448};
  }
  function scale() {
    if (editing) return;
    var view = viewport(), table = el('quotes').firstChild, grid = !current || current.settings.layout === 'grid';
    var count = current ? Math.min(pageSize(), current.rows.length - page * pageSize()) : 6;
    var rows = Math.max(1, grid ? Math.ceil(count / 2) : count);
    var size = Math.max(15, Math.min(view.width / 25, view.height / (8 + rows * (grid ? 7.4 : 4.1))));
    var numbers = el('quotes').querySelectorAll('.price, .change');
    for (var reset = 0; reset < numbers.length; reset++) numbers[reset].style.fontSize = '';
    var available = 0, attempt;
    for (attempt = 0; attempt < 12; attempt++) {
      document.body.style.fontSize = size + 'px';
      var header = el('top'), footer = el('bottom');
      var top = (header.offsetHeight ? header.offsetTop + header.offsetHeight : size * 2.6) + size * .3;
      var bottom = footer.offsetHeight ? view.height - footer.offsetTop : size * 4.8;
      available = Math.max(1, view.height - top - bottom - size * .3);
      el('quotes').style.top = Math.ceil(top) + 'px';
      el('quotes').style.height = Math.floor(available) + 'px';
      if (table && table.tagName === 'TABLE') {
        table.style.height = Math.floor(available) + 'px';
        var tr = table.tBodies[0].rows;
        for (var i = 0; i < tr.length; i++) tr[i].style.height = Math.floor(available / (grid ? rows : rows * 2)) + 'px';
      }
      if (el('quotes').scrollHeight <= available + 2 || size <= 15) break;
      size = Math.max(15, size * .95);
    }
    for (var j = 0; j < numbers.length; j++) {
      var node = numbers[j]; node.style.fontSize = '';
      var font = parseFloat(window.getComputedStyle(node, null).fontSize);
      for (var k = 0; k < 10 && node.clientWidth > 0 && node.scrollWidth > node.clientWidth + 1; k++) { font *= .94; node.style.fontSize = font + 'px'; }
    }
  }
  function tile(row) {
    var p = price(row.price), percent = change(row.changePercent), note = quoteNote(row);
    return '<td class="' + direction(row) + '"><div class="tile-body"><table><tr><td class="tile-code"><span class="market">US</span>' + escape(row.symbol) + '</td><td><div class="tile-name">' + escape(row.name) + '</div></td></tr></table><table class="price-line"><colgroup><col class="price-column"><col></colgroup><tr><td><div class="price tile-price' + (p.length > 9 ? ' long' : p.length > 7 ? ' wide' : '') + '">' + p + '</div></td><td class="session-label">' + sessionLabel(row) + '</td></tr></table><span class="change' + (percent.length > 7 ? ' long' : '') + '">' + percent + '</span>' + (note ? '<div class="quote-note' + (row.error ? ' quote-error' : '') + '">' + escape(note) + '</div>' : '') + '</div></td>';
  }
  function listRow(row) { return '<tr class="main ' + direction(row) + '"><td><div class="company"><span class="market">US</span>' + escape(row.name) + '</div></td><td class="price">' + price(row.price) + '</td><td><span class="change">' + change(row.changePercent) + '</span></td></tr><tr class="sub"><td class="ticker">' + escape(row.symbol) + '</td><td class="reference">' + sessionLabel(row) + '</td><td class="quote-note' + (row.error ? ' quote-error' : '') + '">' + escape(quoteNote(row)) + '</td></tr>'; }
  function updateStatus() {
    var names = {connected:'行情连接正常',connecting:'正在连接行情',reconnecting:'连接中断 · 正在重连',restricted:'行情订阅受限 · 请检查权限',unconfigured:'尚未配置 Finnhub Key',demo:'示例数据 · 非实时行情'};
    var market = current.market || {}, status = names[current.connection] || '行情状态未知';
    if (current.mode !== 'demo' && current.connection !== 'unconfigured') {
      if (market.phase === 'closed') status = '休市 · 自动取数暂停，可手动刷新';
      if (market.phase === 'closing') status = '正在保存收盘价 · 完成后停止取数';
      if (market.phase === 'calendar_unavailable') status = '交易日历需更新 · 已暂停取数';
      var trading = market.tradingPhase;
      var phases = {pre_market:'盘前',post_market:'盘后',overnight:'夜盘',maintenance:'每日暂停',schedule_unconfirmed:'节假日延长时段待确认'};
      if (phases[trading]) status = phases[trading] + ' · 显示最近常规报价';
      if (market.phase === 'closing') status = '正在保存常规收盘价';
      if (trading === 'calendar_unavailable') status = '交易日历需更新 · 显示最近常规报价';
      if (market.manualOnly) status = '仅手动取数 · 点击刷新请求最新报价';
    }
    var manual = current.manualRefresh || {};
    if (manual.phase === 'queued' || refreshSubmitting) status = '已提交刷新 · 正在等待取数';
    if (manual.phase === 'running') status = '正在请求 Finnhub · ' + manual.completed + ' / ' + manual.total;
    if (!manualBusy() && manual.finishedAt) status += ' · 手动刷新 ' + (manual.total - manual.failed) + '/' + manual.total + (manual.failed ? ' · 部分未更新' : '');
    if (manual.saveFailed) status += ' · 报价保存失败';
    if (refreshError) status = refreshError;
    if (localError) status = '本地行情未响应 · 正在重试';
    el('refresh').disabled = !!manualBusy();
    text(el('refresh'), manualBusy() ? '刷新中' : '刷新');
    var interval = countdownText();
    var changed = el('status').textContent !== status || el('countdown-label').textContent !== interval;
    text(el('status'), status); updateCountdown(interval); return changed;
  }
  function draw(force) {
    if (!current || editing) return;
    var statusChanged = updateStatus();
    if (!force && (!displayActive() || timerNow() < nextDraw)) { if (statusChanged) scale(); return; }
    var size = pageSize(), total = Math.max(1, Math.ceil(current.rows.length / size));
    page = Math.max(0, Math.min(page, total - 1));
    var items = current.rows.slice(page * size, (page + 1) * size), html, i;
    if (current.settings.layout === 'grid') {
      html = '<table class="tile-grid"><tbody>';
      for (i = 0; i < items.length; i += 2) html += '<tr>' + tile(items[i]) + (items[i + 1] ? tile(items[i + 1]) : '<td aria-hidden="true"></td>') + '</tr>';
      html += '</tbody></table>';
    } else {
      html = '<table class="list"><colgroup><col class="name-column"><col class="price-column"><col></colgroup><tbody>';
      for (i = 0; i < items.length; i++) html += listRow(items[i]);
      html += '</tbody></table>';
    }
    if (force || html !== screenSignature) { el('quotes').innerHTML = html; screenSignature = html; }
    text(el('quote-time'), pageQuoteTime(items));
    text(el('stock-count'), current.rows.length);
    text(el('page-number'), (page + 1) + ' / ' + total);
    el('previous').disabled = page === 0; el('next').disabled = page + 1 >= total;
    nextDraw = timerNow() + current.settings.displaySeconds * 1000; updateStatus(); scale();
  }
  function request(method, route, data, done, synchronous) {
    var xhr = new XMLHttpRequest(); xhr.open(method, route, !synchronous);
    if (method === 'POST') { xhr.setRequestHeader('Content-Type', 'application/json'); xhr.setRequestHeader('X-Session-Token', token); }
    function finish() { if (xhr.status >= 200 && xhr.status < 300) { var result; try { result = JSON.parse(xhr.responseText); } catch (error) { done('本地数据格式无效'); return; } done(null, result); } else done(xhr.responseText || '本地行情未响应'); }
    if (!synchronous) { xhr.onreadystatechange = function () { if (xhr.readyState === 4) finish(); }; }
    try { xhr.send(data ? JSON.stringify(data) : null); if (synchronous) finish(); } catch (error) { done('本地行情未响应'); }
  }
  function poll(force) { if (stopped || inFlight || preferencesSaving) return; var epoch = stateEpoch; inFlight = true; request('GET', '/api/state', null, function (error, state) { inFlight = false; if (stopped || epoch !== stateEpoch) return; if (error) { localError = true; text(el('status'), '本地行情未响应 · 正在重试'); updateCountdown(countdownText()); return; } var rowsChanged = !current || JSON.stringify(current.rows) !== JSON.stringify(state.rows), manualChanged = !current || JSON.stringify(current.manualRefresh) !== JSON.stringify(state.manualRefresh), wasActive = displayActive(), previousPhase = current && current.market && current.market.phase, previousTrading = current && current.market && current.market.tradingPhase, recovered = localError; localError = false; current = state; draw(force || recovered || manualChanged || wasActive !== displayActive() || previousPhase !== (current.market && current.market.phase) || previousTrading !== (current.market && current.market.tradingPhase) || (!displayActive() && rowsChanged)); }); }
  el('previous').onclick = function () { page--; draw(true); };
  el('next').onclick = function () { page++; draw(true); };
  el('refresh').onclick = function () {
    if (!current || manualBusy() || stopped) return;
    if (window.kindle && window.kindle.dev && window.kindle.dev.setSensitivity) { try { window.kindle.dev.setSensitivity(true, 100); setTimeout(function () { window.kindle.dev.setSensitivity(false); }, 500); } catch (error) {} }
    if (current.mode === 'demo') { poll(true); return; }
    refreshSubmitting = true; refreshError = ''; stateEpoch++; updateStatus();
    request('POST', '/api/refresh', {}, function (error, state) {
      refreshSubmitting = false;
      if (stopped) return;
      if (error) { refreshError = error; updateStatus(); return; }
      localError = false; current = state; draw(true);
    });
  };
  el('settings').onclick = function () {
    if (!current) return; editing = true; el('layout').value = current.settings.layout; el('display-seconds').value = String(current.settings.displaySeconds);
    var lines = []; for (var i = 0; i < current.settings.stocks.length; i++) lines.push(current.settings.stocks[i].symbol + ' ' + current.settings.stocks[i].name);
    el('stocks').value = lines.join('\n'); text(el('settings-error'), ''); el('preferences').className = 'preferences';
  };
  el('cancel-settings').onclick = function () { editing = false; el('preferences').className = 'preferences hidden'; draw(true); };
  el('save-settings').onclick = function () {
    var lines = el('stocks').value.split(/\r?\n/), stocks = [], seen = {}, i;
    for (i = 0; i < lines.length; i++) { var line = lines[i].replace(/^\s+|\s+$/g, ''); if (!line) continue; var match = /^([A-Za-z][A-Za-z0-9.\-]{0,14})\s+(.+)$/.exec(line); if (!match || seen[match[1].toUpperCase()]) { text(el('settings-error'), '每行填写不重复的“代码 名称”。'); return; } var symbol = match[1].toUpperCase(); seen[symbol] = true; stocks.push({symbol:symbol,name:match[2]}); }
    if (!stocks.length || stocks.length > 30) { text(el('settings-error'), '请保留一至三十只股票。'); return; }
    var settings = {version:1,layout:el('layout').value,displaySeconds:Number(el('display-seconds').value),snapshotSeconds:current.settings.snapshotSeconds,pageSize:6,stocks:stocks};
    el('save-settings').disabled = true; preferencesSaving = true; stateEpoch++;
    request('POST', '/api/preferences', settings, function (error, state) { el('save-settings').disabled = false; preferencesSaving = false; if (error) { text(el('settings-error'), error); return; } current = state; editing = false; page = 0; el('preferences').className = 'preferences hidden'; draw(true); });
  };
  function shutdown() { if (stopped) return; stopped = true; request('POST', '/api/quit', {}, function () {}, true); }
  el('quit').onclick = function () { shutdown(); if (window.kindle && window.kindle.appmgr) { try { window.kindle.appmgr.back(); return; } catch (error) {} } text(el('status'), '行情已退出，请返回主页。'); };
  window.onunload = shutdown;
  window.onresize = scale;
  if (window.kindle && window.kindle.gestures) {
    window.kindle.gestures.onswipe = function (direction) {
      if (editing) { var step = (window.innerHeight || 1448) / 2; if (direction === 'up') el('preferences').scrollTop += step; if (direction === 'down') el('preferences').scrollTop -= step; }
      else if (current) { if (direction === 'left') page++; if (direction === 'right') page--; draw(true); }
    };
  }
  scale(); poll(true); setInterval(function () { poll(false); }, 5000);
  setInterval(function () {
    if (stopped || editing || preferencesSaving || !current) return;
    if (!localError && !manualBusy() && displayActive() && timerNow() >= nextDraw) draw(true);
    else updateCountdown(countdownText());
  }, 1000);
})();
