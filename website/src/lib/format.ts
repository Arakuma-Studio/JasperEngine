import type { EditorAsset, Format } from './releases';

/** GitHub's own convention: 1024-based units with the decimal names, so sizes match the release page. */
export function formatBytes(bytes: number): string {
    if (!Number.isFinite(bytes) || bytes <= 0) return '';
    const units = ['B', 'KB', 'MB', 'GB'];
    let v = bytes;
    let i = 0;
    while (v >= 1024 && i < units.length - 1) {
        v /= 1024;
        i++;
    }
    return `${v >= 100 || i === 0 ? Math.round(v) : v.toFixed(1)} ${units[i]}`;
}

const MONTHS = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];

/** "2026-12-06" to "Dec 6, 2026", the same in every time zone (the date is the build's, not the visitor's). */
export function formatDate(isoDate: string): string {
    const m = /^(\d{4})-(\d{2})-(\d{2})/.exec(isoDate);
    if (!m) return isoDate;
    const month = MONTHS[Number(m[2]) - 1];
    return month ? `${month} ${Number(m[3])}, ${m[1]}` : isoDate;
}

export const FORMAT_LABEL: Record<Format, string> = {
    dmg: '.dmg',
    appimage: '.AppImage',
    zip: '.zip',
};

export function archLabel(arch: string | null): string {
    switch (arch) {
        case 'universal':
            return 'Apple silicon and Intel';
        case 'x64':
        case 'x86_64':
        case 'amd64':
            return 'x64';
        case 'arm64':
        case 'aarch64':
            return 'ARM64';
        default:
            return '';
    }
}

export function assetSummary(asset: EditorAsset): string {
    return [FORMAT_LABEL[asset.format], formatBytes(asset.size)].filter(Boolean).join(' · ');
}
