import { animate, createTimeline, stagger } from 'animejs';
import { useEffect, useRef, useState } from 'react';
import { Backdrop, Footer, Nav, SkipLink } from '../components/Chrome';
import { ArrowIcon, CheckIcon, CopyIcon, DownloadIcon, GitHubIcon, PlatformIcon } from '../components/Icons';
import { useI18n } from '../i18n';
import { archLabel, formatBytes, formatDate, FORMAT_LABEL } from '../lib/format';
import { refract, supportsRefraction } from '../lib/glass';
import { useNightly } from '../lib/hooks';
import { LINKS } from '../lib/links';
import { useMotion, whenVisible } from '../lib/motion';
import { PLATFORM_LABEL, type DesktopPlatform } from '../lib/os';
import {
    NIGHTLY_RELEASES_URL,
    primaryAsset,
    type EditorAsset,
    type Nightly,
    type NightlyState,
} from '../lib/releases';
import { Words } from '../sections/Hero';

function CopyDigest({ digest }: { digest: string }) {
    const { t } = useI18n();
    const [copied, setCopied] = useState(false);
    useEffect(() => {
        if (!copied) return;
        const t = setTimeout(() => setCopied(false), 1800);
        return () => clearTimeout(t);
    }, [copied]);
    return (
        <button
            type="button"
            className="digest"
            onClick={() => {
                navigator.clipboard?.writeText(digest).then(() => setCopied(true), () => {});
            }}
            aria-label={copied ? t.download.copied : t.download.copy(digest)}
            title={digest}
        >
            <code>SHA-256 {digest.slice(0, 12)}…</code>
            {copied ? <CheckIcon /> : <CopyIcon />}
        </button>
    );
}

function FileRow({ asset, primary }: { asset: EditorAsset; primary: boolean }) {
    const { lang, t } = useI18n();
    return (
        <li className="file">
            <div className="file__info">
                <span className="file__format">
                    {FORMAT_LABEL[asset.format]}
                    {primary ? <span className="chip chip--small">{t.download.recommended}</span> : null}
                </span>
                <span className="file__meta">
                    {[archLabel(asset.arch, t), formatBytes(asset.size, lang)].filter(Boolean).join(' · ')}
                </span>
                {asset.sha256 ? <CopyDigest digest={asset.sha256} /> : null}
            </div>
            <a className={`btn ${primary ? 'btn--primary' : 'btn--glass'} btn--small`} href={asset.url} aria-label={t.download.downloadFile(asset.name)}>
                <DownloadIcon /> {t.download.download}
            </a>
        </li>
    );
}

function PlatformCard({ state }: { state: NightlyState }) {
    const { t } = useI18n();
    const platform = 'windows';
    const asset = state.status === 'ok' ? primaryAsset(state.nightly, platform) : null;
    return (
        <article className="pcard glass" id="windows-card" aria-labelledby="windows-title">
            <header className="pcard__head">
                <PlatformIcon platform={platform} className="pcard__icon" />
                <h3 className="h3" id="windows-title">
                    {PLATFORM_LABEL[platform]}
                </h3>
            </header>
            {state.status === 'loading' ? (
                <ul className="files" aria-busy="true" aria-label={t.download.loadingBuilds}>
                    <li className="file file--skeleton" />
                </ul>
            ) : asset ? (
                <ul className="files">
                    <FileRow asset={asset} primary />
                </ul>
            ) : (
                <div className="files files--fallback">
                    <a className="btn btn--glass btn--small" href={state.status === 'ok' ? state.nightly.pageUrl : NIGHTLY_RELEASES_URL}>
                        <GitHubIcon /> {t.download.getOnGitHub}
                    </a>
                </div>
            )}
            <div className="pcard__install">
                <h4>{t.download.installTitle}</h4>
                <ol>
                    {t.download.install.windows.map((s) => (
                        <li key={s}>{s}</li>
                    ))}
                </ol>
            </div>
        </article>
    );
}

function Recommended({ state }: { state: NightlyState }) {
    const { lang, t } = useI18n();
    const d = t.download;
    const platform: DesktopPlatform = 'windows';
    const card = useRef<HTMLDivElement>(null);
    useEffect(() => {
        if (!card.current || !supportsRefraction()) return;
        return refract(card.current, { radius: 34, bezel: 22, strength: 44 });
    }, []);

    const nightly: Nightly | null = state.status === 'ok' ? state.nightly : null;
    const asset = nightly && platform ? primaryAsset(nightly, platform) : null;

    const body = (
        <div className="rec__main">
            <PlatformIcon platform={platform} className="rec__icon" />
            <p className="rec__title">{d.recTitle(PLATFORM_LABEL[platform])}</p>
            <p className="rec__file">
                {asset
                    ? `${asset.name} · ${formatBytes(asset.size, lang)}`
                    : state.status === 'loading'
                      ? d.finding
                      : d.onReleases}
            </p>
            <div className="rec__actions">
                {state.status === 'unavailable' ? (
                    <a className="btn btn--primary btn--large" href={NIGHTLY_RELEASES_URL}>
                        <GitHubIcon /> {d.openNightlies}
                    </a>
                ) : (
                    <a className="btn btn--primary btn--large" href={asset ? asset.url : '#platforms'}>
                        <DownloadIcon /> {t.dl.downloadFor(PLATFORM_LABEL[platform])}
                    </a>
                )}
            </div>
        </div>
    );

    return (
        <div className="rec glass" ref={card} data-intro>
            {body}
            <dl className="rec__facts">
                <div>
                    <dt>{d.facts.build}</dt>
                    <dd>{nightly ? <code>{nightly.tag}</code> : state.status === 'loading' ? <span className="skel" /> : d.facts.nightly}</dd>
                </div>
                <div>
                    <dt>{d.facts.built}</dt>
                    <dd>{nightly ? formatDate(nightly.date, lang) : state.status === 'loading' ? <span className="skel" /> : d.facts.everyNight}</dd>
                </div>
                <div>
                    <dt>{d.facts.checksums}</dt>
                    <dd>
                        {nightly?.checksumsUrl ? (
                            <a className="inline-link" href={nightly.checksumsUrl}>
                                SHA256SUMS
                            </a>
                        ) : state.status === 'loading' ? (
                            <span className="skel" />
                        ) : (
                            d.facts.onEachRelease
                        )}
                    </dd>
                </div>
                <div>
                    <dt>{d.facts.changes}</dt>
                    <dd>
                        <a className="inline-link" href={nightly ? nightly.pageUrl : NIGHTLY_RELEASES_URL}>
                            {d.facts.releaseNotes}
                        </a>
                    </dd>
                </div>
            </dl>
            {state.status === 'unavailable' ? (
                <p className="rec__error" role="status">
                    <span className="dot dot--warn" aria-hidden="true" /> {d.reason[state.reason]} {d.onGitHub}
                </p>
            ) : null}
        </div>
    );
}

export function DownloadPage() {
    const { t } = useI18n();
    const d = t.download;
    const state = useNightly();
    const root = useRef<HTMLElement>(null);

    useMotion(root, (scope) => {
        const el = root.current;
        const html = document.documentElement;
        if (!el || scope.matches.reduce) {
            html.classList.remove('js-intro');
            return;
        }
        createTimeline({ defaults: { ease: 'out(4)' } })
            .add(document.querySelectorAll('.backdrop__field'), { opacity: [0, 0.45], duration: 1600, ease: 'out(2)' }, 0)
            .add(document.querySelector('.nav__bar') ?? [], { opacity: [0, 1], y: [-18, 0], duration: 900 }, 80)
            .add('.rec', { opacity: [0, 1], y: [40, 0], scale: [0.97, 1], duration: 1200 }, 520)
            .add('.notice', { opacity: [0, 1], y: [20, 0], duration: 900 }, 760);
        html.classList.remove('js-intro');

        const grid = el.querySelector('.pcards');
        if (grid) {
            animate(grid.querySelectorAll('.pcard'), {
                opacity: [0, 1],
                y: [50, 0],
                duration: 1100,
                delay: stagger(110),
                ease: 'out(4)',
                autoplay: whenVisible(grid, '6%'),
            });
        }
        el.querySelectorAll('[data-reveal-group]').forEach((g) => {
            animate(g.children, { opacity: [0, 1], y: [30, 0], duration: 1000, delay: stagger(100), ease: 'out(4)', autoplay: whenVisible(g) });
        });
    });

    // When the builds arrive, their rows settle in instead of popping.
    useEffect(() => {
        if (state.status !== 'ok' || window.matchMedia('(prefers-reduced-motion: reduce)').matches) return;
        animate(document.querySelectorAll('.file, .rec__file, .rec__facts dd'), {
            opacity: [0, 1],
            y: [8, 0],
            duration: 600,
            delay: stagger(30),
            ease: 'out(3)',
        });
    }, [state.status]);

    return (
        <>
            <SkipLink />
            <Backdrop />
            <Nav page="download" />
            <main id="main" ref={root}>
                <section className="dlh wrap" aria-labelledby="download-title">
                    <h1 className="h1 dlh__title" id="download-title">
                        <Words text={d.title} />
                    </h1>
                    <p className="lead dlh__lead">
                        {d.lead.before}
                        <code>main</code>
                        {d.lead.after}
                    </p>
                    <Recommended state={state} />
                    <div className="notice glass" data-intro role="note">
                        <span className="dot dot--warn" aria-hidden="true" />
                        <p>
                            <strong>{d.notice.title}</strong>
                            {d.notice.before}
                            <code>main</code>
                            {d.notice.after}
                        </p>
                    </div>
                </section>

                <section className="wrap dl-section" id="platforms" aria-labelledby="platforms-title">
                    <div className="dl-section__head">
                        <h2 className="h2" id="platforms-title">
                            {d.platformsTitle}
                        </h2>
                    </div>
                    <div className="pcards">
                        <PlatformCard state={state} />
                    </div>
                </section>

                <section className="wrap dl-section" aria-labelledby="more-title">
                    <h2 className="sr-only" id="more-title">
                        {d.moreTitle}
                    </h2>
                    <div className="more" data-reveal-group>
                        <article className="more__card glass">
                            <h3 className="h3">{d.check.title}</h3>
                            <p className="body">{d.check.text}</p>
                            <pre className="code more__code">
                                <code>
                                    <span className="tok-c"># Windows (PowerShell)</span>
                                    {'\n'}Get-FileHash JasperEngine-*.zip -Algorithm SHA256
                                </code>
                            </pre>
                        </article>
                        <article className="more__card glass">
                            <h3 className="h3">{d.source.title}</h3>
                            <p className="body">{d.source.text}</p>
                            <pre className="code more__code">
                                <code>
                                    tools/build.sh linux{'\n'}build/linux/editor-install/bin/jasperengine-editor
                                </code>
                            </pre>
                            <a className="text-link" href={LINKS.gettingStarted}>
                                {d.source.link} <ArrowIcon />
                            </a>
                        </article>
                        <article className="more__card glass">
                            <h3 className="h3">{d.mobile.title}</h3>
                            <p className="body">{d.mobile.text}</p>
                            <a className="text-link" href={LINKS.shipping}>
                                {d.mobile.link} <ArrowIcon />
                            </a>
                        </article>
                    </div>
                </section>
            </main>
            <Footer />
        </>
    );
}
