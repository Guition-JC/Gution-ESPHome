// Lovelace 资源 /local/jc-voice-commands.js，类型 JavaScript 模块。
const messages = {
  "Starting": "语音模型正在启动",
  "Busy or SR unavailable": "设备忙或语音识别未就绪，请稍后重试",
  "Updating": "设备正在更新命令词",
  "Invalid pinyin or action": "请检查拼音和动作格式",
  "Duplicate command": "拼音与现有命令重复",
  "Command limit reached": "已达到 200 条上限",
  "Command changed": "这条命令已被修改，请复制草稿，取消编辑后重新选择",
  "Rejected by MultiNet": "语音模型不支持这条命令，请修改拼音",
  "Active, flash save failed": "命令已生效，写入闪存失败，重启后可能丢失",
  "Command table failed": "设备加载命令表失败",
};

function voiceDevices(hass) {
  const services = hass?.services?.esphome || {};
  return Object.keys(services).filter(s => s.endsWith("_voice_list"))
    .map(s => s.slice(0, -"_voice_list".length)).filter(d => services[d + "_voice_edit"]);
}

class JCVoiceCommands extends HTMLElement {
  static getStubConfig(hass) {
    const devices = voiceDevices(hass);
    return devices.length === 1 ? { device: devices[0] } : {};
  }

  static getConfigForm() {
    return {
      schema: [{ name: "device", selector: { text: {} } }],
      computeLabel: () => "ESPHome 设备前缀",
      computeHelper: () => "只有一台面板时可留空。多台时填入预览中列出的前缀，如 jc4848f540_a1b2c3。",
    };
  }

  constructor() {
    super();
    const root = this.attachShadow({ mode: "open" });
    root.innerHTML = `
      <style>
        ha-card { display:block; padding:16px; color:var(--primary-text-color); }
        header, footer, .row { display:flex; align-items:center; gap:8px; }
        header { flex-wrap:wrap; }
        strong { font-size:18px; font-weight:500; }
        small, p { color:var(--secondary-text-color); font-size:14px; }
        p { margin:8px 0; }
        button, input { font:inherit; color:inherit; border-radius:8px; min-height:40px; }
        button { background:none; color:var(--primary-color); border:none; cursor:pointer; padding:0 10px; }
        button:hover { background:var(--secondary-background-color); }
        button:disabled { cursor:default; opacity:.45; }
        #save { background:var(--primary-color); color:var(--text-primary-color,white); }
        #remove, .warning { color:var(--error-color,#b3261e); }
        #refresh, #cancel { margin-left:auto; }
        form { margin:14px 0; }
        input { font-size:16px; width:100%; box-sizing:border-box; padding:8px;
                background:var(--card-background-color); border:1px solid var(--divider-color,#999); }
        #list { max-height:350px; overflow-y:auto; }
        .row { width:100%; text-align:left; min-height:58px; padding:8px 2px;
               border-radius:0; border-top:1px solid var(--divider-color,#ddd); }
        .row span { flex:1; color:var(--primary-text-color); overflow-wrap:anywhere; }
        .row small { display:block; }
        [role=status] { overflow-wrap:anywhere; }
        [role=status]:empty { margin:0; }
      </style>
      <ha-card>
        <header>
          <strong>语音命令词</strong><small id="count"></small>
          <button id="refresh">刷新</button><button id="add" disabled>＋ 新增命令词</button>
        </header>
        <form hidden>
          <label for="rule"></label>
          <input id="rule" maxlength="134" required autocomplete="off" autocapitalize="off"
                 spellcheck="false" placeholder="da kai tai deng=46_on">
          <p>无声调小写拼音=动作。音节间用空格，如 kai deng=all_on 或 guan deng=off:light.desk</p>
          <footer>
            <button id="remove" type="button">删除</button>
            <button id="cancel" type="button">取消</button>
            <button id="save">保存</button>
          </footer>
        </form>
        <p role="status"></p>
        <div id="list"></div>
      </ha-card>`;
    this.find = selector => root.querySelector(selector);
    this.form = this.find("form");
    // HA 的表单兼容层不支持迭代 form.elements，直接使用静态控件列表。
    this.controls = this.form.querySelectorAll("input, button");
    this.input = this.find("input");
    this.list = this.find("#list");
    this.find("#refresh").onclick = () => this.update();
    this.find("#add").onclick = () => this.open(0, "");
    this.find("#cancel").onclick = () => this.closeEditor();
    this.find("#remove").onclick = () => {
      if (window.confirm("删除命令 “" + this.edit.previous + "” 吗？")) this.update("");
    };
    this.form.onsubmit = event => {
      event.preventDefault();
      const value = this.input.value.trim();
      if (!value || value === "-") return this.notify("如需移除命令，请点击删除", true);
      this.update(value);
    };
  }

  setConfig(config) {
    const device = config.device || "";
    if (device && !/^[a-z0-9_]+$/.test(device)) throw new Error("device 应填写 ESPHome 动作前缀，例如 jc4848f540_a1b2c3");
    if (device === this.configured) return;
    this.configured = device;
    this.device = "";
    this.rows = [];
    this.loaded = false;
    this.list.replaceChildren();
    this.find("#count").textContent = "";
    this.closeEditor();
    this.connect();
  }

  set hass(hass) {
    this.ha = hass;
    this.connect();
  }

  connect() {
    // HA 频繁推送状态，首次绑定后保留当前设备和编辑草稿。
    if (!this.ha || this.device || this.configured === undefined) return;
    const devices = voiceDevices(this.ha);
    if (!this.configured && devices.length !== 1) {
      this.notify(devices.length ? "发现多台设备，请在卡片配置中填写一个设备前缀。" + devices.join("、")
                                 : "等待 ESPHome 语音动作，请确认面板已联网并已更新语音固件。");
      return;
    }
    this.device = this.configured || devices[0];
    this.update();
  }

  notify(text, warning = false) {
    const status = this.find("[role=status]");
    status.textContent = messages[text] || text;
    status.classList.toggle("warning", warning);
  }

  open(slot, previous) {
    this.edit = { slot, previous };
    this.find("label").textContent = slot ? "编辑命令词 #" + slot : "新增命令词";
    this.find("#remove").hidden = !slot;
    this.input.value = previous;
    this.form.hidden = false;
    this.lock(false);
    this.input.focus();
  }

  closeEditor() {
    this.form.hidden = true;
    this.edit = null;
    this.input.value = "";
    this.notify("");
    this.lock(false);
  }

  lock(busy) {
    this.busy = busy;
    this.controls.forEach(control => { control.disabled = busy; });
    this.find("#refresh").disabled = busy;
    this.find("#add").disabled = busy || !this.loaded || !!this.edit || this.rows.length >= 200;
    this.list.inert = busy || !!this.edit;
  }

  async call(action, data) {
    const result = await this.ha.callWS({
      type: "call_service", domain: "esphome", service: this.device + "_voice_" + action,
      service_data: data, return_response: true,
    });
    if (!result?.response) throw new Error("设备未返回结果");
    return result.response;
  }

  async update(value) {
    if (!this.device) return this.connect();
    if (this.busy) return;
    const device = this.device;
    this.lock(true);
    let feedback = "";
    try {
      if (value !== undefined) {
        this.notify("正在更新命令词…");
        const result = await this.call("edit", { ...this.edit, value });
        if (device !== this.device) return;
        if (!result.ok) feedback = result.status || "更新失败";
        if (result.ok || feedback === "Active, flash save failed") {
          this.closeEditor();
          this.lock(true);
        }
      }
      this.notify("正在读取命令词…");
      const rows = [];
      let cursor = 0, status;
      do {
        const page = await this.call("list", { cursor });
        if (device !== this.device) return;
        if (!Array.isArray(page.rows) || rows.length + page.rows.length > 200 ||
            !Number.isInteger(page.next) || (page.next && (page.next <= cursor || page.next > 200)))
          throw new Error("设备返回的命令列表无效");
        rows.push(...page.rows);
        cursor = page.next;
        status = page.status;
      } while (cursor);
      this.renderRows(rows);
      this.notify(feedback || (status === "Ready" ? "" : status), !!feedback || status !== "Ready");
    } catch (error) {
      if (device === this.device) {
        const reason = feedback ? (messages[feedback] || feedback) + "。" : "";
        this.notify(reason + "请刷新核对设备状态。" + (error.message || error), true);
      }
    } finally {
      if (device === this.device) this.lock(false);
    }
  }

  renderRows(rows) {
    this.rows = rows;
    this.loaded = true;
    this.find("#count").textContent = rows.length + " / 200";
    const top = this.list.scrollTop;
    this.list.replaceChildren(...rows.map(({ slot, value }) => {
      const row = document.createElement("button");
      row.className = "row";
      row.innerHTML = "<small></small><span></span>编辑";
      row.firstElementChild.textContent = "#" + slot;
      const [phrase, action] = value.split("=");
      const detail = document.createElement("small");
      detail.textContent = action;
      row.lastElementChild.append(phrase, detail);
      row.onclick = () => this.open(slot, value);
      return row;
    }));
    this.list.scrollTop = top;
  }

  getCardSize() { return 8; }
}

if (!customElements.get("jc-voice-commands")) customElements.define("jc-voice-commands", JCVoiceCommands);

// HA 的“添加卡片”选择器单独读取 customCards，type 不带 custom: 前缀。
window.customCards ??= [];
if (!window.customCards.some(card => card.type === "jc-voice-commands")) {
  window.customCards.push({
    type: "jc-voice-commands",
    name: "JC4848F540 语音命令词",
    description: "查看、新增、修改和删除面板的离线语音命令，最多 200 条。",
    preview: false,
  });
}
