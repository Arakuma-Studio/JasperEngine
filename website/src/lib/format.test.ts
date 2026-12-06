import { describe, expect, it } from 'vitest';
import { archLabel, formatBytes, formatDate } from './format';

describe('formatBytes', () => {
    it('matches the sizes GitHub shows on the release page', () => {
        expect(formatBytes(217332216)).toBe('207 MB');
        expect(formatBytes(365020011)).toBe('348 MB');
        expect(formatBytes(31530)).toBe('30.8 KB');
        expect(formatBytes(512)).toBe('512 B');
        expect(formatBytes(1610612736)).toBe('1.5 GB');
    });

    it('prints nothing for a missing size', () => {
        expect(formatBytes(0)).toBe('');
        expect(formatBytes(Number.NaN)).toBe('');
    });
});

describe('formatDate', () => {
    it('formats the tag date without shifting it to the local time zone', () => {
        expect(formatDate('2026-12-06')).toBe('Dec 6, 2026');
        expect(formatDate('2027-01-31T23:59:00Z')).toBe('Jan 31, 2027');
    });

    it('passes through what it cannot read', () => {
        expect(formatDate('soon')).toBe('soon');
        expect(formatDate('2026-13-01')).toBe('2026-13-01');
    });
});

describe('archLabel', () => {
    it('names architectures for people', () => {
        expect(archLabel('universal')).toBe('Apple silicon and Intel');
        expect(archLabel('x86_64')).toBe('x64');
        expect(archLabel('aarch64')).toBe('ARM64');
        expect(archLabel(null)).toBe('');
    });
});
