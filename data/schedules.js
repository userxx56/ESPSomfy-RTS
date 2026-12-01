// ESPSomfy-RTS Scheduler UI. Uses getJSON/putJSON from index.js.
var schedUI = {
    shades: [], groups: [], items: [], editing: null,
    dayNames: ['Sun', 'Mon', 'Tue', 'Wed', 'Thu', 'Fri', 'Sat'],
    el(tag, attrs, text) {
        let e = document.createElement(tag);
        if (attrs) for (let k in attrs) e.setAttribute(k, attrs[k]);
        if (typeof text !== 'undefined') e.textContent = text;
        return e;
    },
    fmt(min) {
        if (min < 0) return '--';
        let h = Math.floor(min / 60), m = min % 60;
        return (h < 10 ? '0' : '') + h + ':' + (m < 10 ? '0' : '') + m;
    },
    parse(v) {
        if (!v || v.indexOf(':') < 0) return -1;
        let p = v.split(':');
        return parseInt(p[0], 10) * 60 + parseInt(p[1], 10);
    },
    targetName(s) {
        let list = s.targetType === 1 ? this.groups : this.shades;
        let idKey = s.targetType === 1 ? 'groupId' : 'shadeId';
        let t = list.find(x => x[idKey] === s.targetId);
        return t ? t.name + (s.targetType === 1 ? ' (group)' : '') : '(missing target)';
    },
    daysText(mask) {
        if (mask === 0x7F) return 'Every day';
        if (mask === 0x3E) return 'Mon-Fri';
        if (mask === 0x41) return 'Sat-Sun';
        let out = [];
        for (let i = 1; i <= 7; i++) { let d = i % 7; if (mask & (1 << d)) out.push(this.dayNames[d]); }
        return out.join(' ');
    },
    load() {
        let root = document.getElementById('divSchedules');
        if (!root) return;
        getJSON('/shades', (e1, shades) => {
            getJSON('/groups', (e2, groups) => {
                this.shades = shades || []; this.groups = groups || [];
                getJSON('/schedules', (err, data) => {
                    if (err || !data) { this.setMsg('Could not load schedules.', true); return; }
                    this.apply(data);
                });
            });
        });
    },
    apply(data) {
        this.items = data.schedules || [];
        let t = document.getElementById('spanSchedTime');
        if (t) t.textContent = data.time && data.time.valid ? `${data.time.local} ${data.time.zone}` : 'not synced yet - schedules will not run until the clock is set';
        this.render();
    },
    setMsg(msg, isErr) {
        let m = document.getElementById('spanSchedMsg');
        if (m) { m.textContent = msg || ''; m.style.color = isErr ? 'red' : '#00bcd4'; }
    },
    render() {
        let list = document.getElementById('divSchedList');
        list.innerHTML = '';
        if (this.items.length === 0) list.appendChild(this.el('div', { style: 'padding:10px;text-align:center;color:#757575;' }, 'No schedules yet.'));
        this.items.forEach(s => {
            let card = this.el('div', { style: 'border:1px solid #ccc;border-radius:6px;padding:8px;margin:8px 0;' + (s.enabled ? '' : 'opacity:.55;') });
            card.appendChild(this.el('div', { style: 'font-weight:bold;' }, s.name || 'Schedule ' + s.id));
            card.appendChild(this.el('div', { style: 'font-size:14px;' }, this.targetName(s)));
            card.appendChild(this.el('div', { style: 'font-size:14px;' }, `Up ${this.fmt(s.upMinute)}   Down ${this.fmt(s.downMinute)}`));
            card.appendChild(this.el('div', { style: 'font-size:13px;color:#757575;' }, this.daysText(s.days) + (s.enabled ? '' : ' (disabled)')));
            let row = this.el('div', { style: 'margin-top:6px;' });
            let bTog = this.el('button', { type: 'button', style: 'width:auto;display:inline-block;margin-right:6px;padding:4px 12px;' }, s.enabled ? 'Disable' : 'Enable');
            bTog.onclick = () => this.save({ id: s.id, enabled: !s.enabled });
            let bEdit = this.el('button', { type: 'button', style: 'width:auto;display:inline-block;margin-right:6px;padding:4px 12px;' }, 'Edit');
            bEdit.onclick = () => this.edit(s);
            let bDel = this.el('button', { type: 'button', style: 'width:auto;display:inline-block;padding:4px 12px;' }, 'Delete');
            bDel.onclick = () => { if (confirm('Delete this schedule?')) putJSON('/deleteSchedule', { id: s.id }, (err, d) => err ? this.setMsg(err.desc || 'Delete failed', true) : (this.setMsg('Deleted.'), this.apply(d))); };
            row.append(bTog, bEdit, bDel);
            card.appendChild(row);
            list.appendChild(card);
        });
    },
    edit(s) {
        this.editing = s || null;
        document.getElementById('divSchedEdit').style.display = '';
        document.getElementById('btnSchedAdd').style.display = 'none';
        document.getElementById('fldSchedName').value = s ? s.name : '';
        let sel = document.getElementById('selSchedTarget');
        sel.innerHTML = '';
        this.shades.forEach(x => { let o = this.el('option', { value: 'S' + x.shadeId }, x.name); sel.appendChild(o); });
        this.groups.forEach(x => { let o = this.el('option', { value: 'G' + x.groupId }, x.name + ' (group)'); sel.appendChild(o); });
        if (s) sel.value = (s.targetType === 1 ? 'G' : 'S') + s.targetId;
        else if (this.groups.length) sel.value = 'G' + this.groups[0].groupId;
        let up = s ? s.upMinute : 420, down = s ? s.downMinute : 1230;   // defaults 07:00 / 20:30
        document.getElementById('cbSchedUp').checked = up >= 0;
        document.getElementById('fldSchedUp').value = up >= 0 ? this.fmt(up) : '07:00';
        document.getElementById('cbSchedDown').checked = down >= 0;
        document.getElementById('fldSchedDown').value = down >= 0 ? this.fmt(down) : '20:30';
        let days = s ? s.days : 0x3E;                                    // default Mon-Fri
        for (let d = 0; d < 7; d++) document.getElementById('cbSchedDay' + d).checked = (days & (1 << d)) !== 0;
        document.getElementById('cbSchedEnabled').checked = s ? s.enabled : true;
        this.setMsg('');
    },
    setDays(mask) { for (let d = 0; d < 7; d++) document.getElementById('cbSchedDay' + d).checked = (mask & (1 << d)) !== 0; },
    cancel() {
        document.getElementById('divSchedEdit').style.display = 'none';
        document.getElementById('btnSchedAdd').style.display = '';
        this.editing = null;
    },
    submit() {
        let t = document.getElementById('selSchedTarget').value;
        if (!t) { this.setMsg('Choose a blind or group.', true); return; }
        let days = 0;
        for (let d = 0; d < 7; d++) if (document.getElementById('cbSchedDay' + d).checked) days |= (1 << d);
        let obj = {
            name: document.getElementById('fldSchedName').value.trim().substring(0, 20),
            targetType: t[0] === 'G' ? 1 : 0,
            targetId: parseInt(t.substring(1), 10),
            upMinute: document.getElementById('cbSchedUp').checked ? this.parse(document.getElementById('fldSchedUp').value) : -1,
            downMinute: document.getElementById('cbSchedDown').checked ? this.parse(document.getElementById('fldSchedDown').value) : -1,
            days: days,
            enabled: document.getElementById('cbSchedEnabled').checked
        };
        if (this.editing) obj.id = this.editing.id;
        this.save(obj);
    },
    save(obj) {
        putJSON('/saveSchedule', obj, (err, data) => {
            if (err) { this.setMsg((err && err.desc) || 'Save failed', true); return; }
            this.setMsg('Saved.');
            this.cancel();
            this.apply(data);
        });
    }
};
