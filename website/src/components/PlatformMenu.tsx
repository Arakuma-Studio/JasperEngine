import { animate, stagger } from 'animejs';
import { useEffect, useId, useRef, useState, type KeyboardEvent, type ReactNode } from 'react';
import { archLabel, formatBytes, FORMAT_LABEL } from '../lib/format';
import { DESKTOP_PLATFORMS, PLATFORM_LABEL } from '../lib/os';
import { assetsFor, NIGHTLY_RELEASES_URL, type NightlyState } from '../lib/releases';
import { ArrowIcon, ChevronIcon, PlatformIcon } from './Icons';

interface Props {
    state: NightlyState;
    triggerLabel: ReactNode;
    triggerClassName: string;
    align?: 'start' | 'end';
}

const reduceMotion = () => window.matchMedia('(prefers-reduced-motion: reduce)').matches;

/** "Other platforms": a disclosure listing every editor build of the latest nightly. */
export function PlatformMenu({ state, triggerLabel, triggerClassName, align = 'start' }: Props) {
    const [open, setOpen] = useState(false);
    const id = useId();
    const root = useRef<HTMLDivElement>(null);
    const panel = useRef<HTMLDivElement>(null);
    const trigger = useRef<HTMLButtonElement>(null);

    useEffect(() => {
        if (!open) return;
        const el = panel.current;
        if (el && !reduceMotion()) {
            animate(el, { opacity: [0, 1], y: [-8, 0], scale: [0.97, 1], duration: 420, ease: 'out(4)' });
            animate(el.querySelectorAll('.menu__item'), {
                opacity: [0, 1],
                x: [-6, 0],
                duration: 380,
                delay: stagger(28, { start: 60 }),
                ease: 'out(3)',
            });
        }
        const onDown = (e: PointerEvent) => {
            if (!root.current?.contains(e.target as Node)) setOpen(false);
        };
        document.addEventListener('pointerdown', onDown);
        return () => document.removeEventListener('pointerdown', onDown);
    }, [open]);

    const onKeyDown = (e: KeyboardEvent<HTMLDivElement>) => {
        if (e.key === 'Escape' && open) {
            e.preventDefault();
            setOpen(false);
            trigger.current?.focus();
            return;
        }
        if ((e.key === 'ArrowDown' || e.key === 'ArrowUp') && open) {
            const items = Array.from(panel.current?.querySelectorAll<HTMLAnchorElement>('a') ?? []);
            if (!items.length) return;
            e.preventDefault();
            const i = items.indexOf(document.activeElement as HTMLAnchorElement);
            const next = e.key === 'ArrowDown' ? (i + 1) % items.length : (i - 1 + items.length) % items.length;
            items[next]?.focus();
        }
    };

    const panelClass = `menu__panel glass${align === 'end' ? ' menu__panel--end' : ''}`;

    return (
        <div className={open ? 'menu menu--open' : 'menu'} ref={root} onKeyDown={onKeyDown}>
            <button
                ref={trigger}
                type="button"
                className={triggerClassName}
                aria-expanded={open}
                aria-controls={id}
                onClick={() => setOpen((o) => !o)}
            >
                {triggerLabel}
                <ChevronIcon className="menu__chevron" />
            </button>
            <div className={panelClass} id={id} ref={panel} hidden={!open}>
                {DESKTOP_PLATFORMS.map((p) => {
                    const assets = state.status === 'ok' ? assetsFor(state.nightly, p) : [];
                    return (
                        <ul className="menu__group" key={p} aria-label={PLATFORM_LABEL[p]}>
                            {assets.length > 0 ? (
                                assets.map((a) => (
                                    <li key={a.name}>
                                        <a className="menu__item" href={a.url} onClick={() => setOpen(false)}>
                                            <PlatformIcon platform={p} />
                                            <span className="menu__item-name">
                                                {PLATFORM_LABEL[p]} <span className="muted">{FORMAT_LABEL[a.format]}</span>
                                                <span className="menu__item-meta">{archLabel(a.arch)}</span>
                                            </span>
                                            <span className="menu__item-size">{formatBytes(a.size)}</span>
                                        </a>
                                    </li>
                                ))
                            ) : (
                                <li>
                                    <a
                                        className="menu__item"
                                        href={state.status === 'loading' ? `/download/#${p}` : NIGHTLY_RELEASES_URL}
                                    >
                                        <PlatformIcon platform={p} />
                                        <span className="menu__item-name">
                                            {PLATFORM_LABEL[p]}
                                            <span className="menu__item-meta">
                                                {state.status === 'loading' ? 'Finding the latest nightly' : 'On GitHub releases'}
                                            </span>
                                        </span>
                                        <span />
                                    </a>
                                </li>
                            )}
                        </ul>
                    );
                })}
                <ul className="menu__group">
                    <li>
                        <a className="menu__item menu__all" href="/download/">
                            <ArrowIcon />
                            <span className="menu__item-name">All downloads and checksums</span>
                        </a>
                    </li>
                </ul>
            </div>
        </div>
    );
}
