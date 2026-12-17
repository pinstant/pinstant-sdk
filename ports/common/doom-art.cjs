// Generate both engine wordmarks and the doomgeneric media set. Node 22+.
// Pixel art drawn from integer glyphs and a perspective grid. No game data.
const { deflateSync, crc32 } = require('node:zlib');
const { writeFileSync, mkdirSync } = require('node:fs');
const { join } = require('node:path');

function u32(n) {
    const b = Buffer.alloc(4);
    b.writeUInt32BE(n);
    return b;
}
function chunk(tag, bytes) {
    const data = Buffer.concat([Buffer.from(tag), bytes]);
    return Buffer.concat([u32(bytes.length), data, u32(crc32(data))]);
}
function render(port, name, w, h, scale, pixel) {
    const stride = 1 + w * scale * 4;
    const data = Buffer.alloc(stride * h * scale);
    for (let y = 0; y < h; ++y) {
        for (let x = 0; x < w; ++x) {
            const color = pixel(x, y);
            if (color == null) continue;
            const rgba = color * 256 + 255;
            for (let n = 0; n < scale; ++n)
                data.writeUInt32BE(rgba, y * scale * stride + 1 + 4 * (x * scale + n));
        }
        for (let n = 1; n < scale; ++n)
            data.copy(data, (y * scale + n) * stride, y * scale * stride, (y * scale + 1) * stride);
    }
    const path = join(__dirname, '..', port, 'media');
    mkdirSync(path, { recursive: true });
    writeFileSync(join(path, name + '.png'), Buffer.concat([
        Buffer.from('89504e470d0a1a0a', 'hex'),
        chunk('IHDR', Buffer.concat([u32(w * scale), u32(h * scale), Buffer.from([8, 6, 0, 0, 0])])),
        chunk('IDAT', deflateSync(data, {level: 9})), chunk('IEND', Buffer.alloc(0))
    ]));
}

const glyphs = {
    C:[15,16,16,16,16,16,15], D:[30,17,17,17,17,17,30],
    E:[31,16,16,30,16,16,31], G:[15,16,16,23,17,17,15],
    I:[31,4,4,4,4,4,31], M:[17,27,21,21,17,17,17],
    N:[17,25,25,21,19,19,17], O:[14,17,17,17,17,17,14],
    P:[30,17,17,30,16,16,16], R:[30,17,17,30,20,18,17],
    S:[15,16,16,14,1,1,30], Y:[17,17,10,4,4,4,4]
};
function lettering(text, warm = false) {
    const w = text.length * 24 + 6;
    function ink(x, y) {
        if (y < 0 || y >= 28) return false;
        x -= 1 + Math.floor((27 - y) / 5);
        if (x < 0 || x % 24 >= 20) return false;
        return glyphs[text[Math.floor(x / 24)]]?.[y >> 2] & (16 >> ((x % 24) >> 2));
    }
    function pixel(x,y) {
        if (ink(x,y)) {
            if (!ink(x,y-1)) return 0xfff9cd;
            if (warm) return y < 13 ? 0xffc556 : y < 19 ? 0xff6b33 : 0xff372c;
            return y < 13 ? 0xdcfff3 : y < 19 ? 0x52ffe2 : 0x1eddcd;
        }
        if (ink(x,y-3)) return warm ? 0xa22220 : 0x1871a2;
        for (let i = -1; i <= 1; ++i)
            for (let j = -1; j <= 4; ++j)
                if (ink(x+i, y-j)) return 0x100f28;
    }
    return {w, pixel};
}
for (const [port, title] of [['doom','CRISPY DOOM'], ['doomgeneric','DOOMGENERIC']]) {
    const word = lettering(title, port === 'doom');
    render(port, 'logo', word.w, 33, 4, (x,y) => word.pixel(x,y-1));
}
function mix(a, b, p) {
    let color = 0;
    for (const k of [0, 8, 16])
        color |= Math.round(((a >> k) & 255) * (1-p) + ((b >> k) & 255) * p) << k;
    return color;
}
for (const [name,w,h,s] of [['icon',128,128,4], ['card',320,180,4], ['hero',480,155,4]]) {
    const word = lettering(name === 'icon' ? 'DG' : 'DOOMGENERIC');
    render('doomgeneric', name, w,h,s, (x,y) => {
        const u = x - w/2, v = y - Math.floor(h*.59);
        const logo = word.pixel(x - (w-word.w)/2, v+19);
        if (logo != null) return logo;
        if (v > 0) {
            const a = v / h;
            const line = Math.abs(u % (v*.70)) < 1.2 || Math.floor(260/v) !== Math.floor(260/(v+1));
            return mix(line ? 0x0fbfbf : 0x115d75, 0x0b0c2a, Math.min(1, a*2.3));
        }
        const r = h*.37;
        if (u*u + (v+6)**2 < r*r && (v < -33 || v % 5))
            return mix(0xff406e, 0xffd56a, Math.min(1, -v/r));
        const step = Math.floor(Math.abs(u)/9);
        if (Math.abs(u) > r*.83 && -v < ((step*51) % 19)+step*1.4)
            return Math.abs(u)%9 === 0 ? 0x813356 : 0x191331;
        return ((x*2089 + y*521 + x*y*7) % 613 === 1) ? 0x9afffc :
            mix(0xd63c74, 0x0b0c2a, Math.min(1, -2*v/h));
    });
}
