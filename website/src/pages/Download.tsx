import { animate, createTimeline, stagger } from 'animejs';
import { useEffect, useRef, useState } from 'react';
import { Backdrop, Footer, Nav, SkipLink } from '../components/Chrome';
import { AndroidIcon, ArrowIcon, CheckIcon, CopyIcon, DownloadIcon, ExternalIcon, GitHubIcon, PhoneIcon, PlatformIcon, WebIcon } from '../components/Icons';
import { archLabel, formatBytes, formatDate, FORMAT_LABEL } from '../lib/format';
import { refract, supportsRefraction } from '../lib/glass';
import { useDesktopPlatform, useNightly } from '../lib/hooks';
import { LINKS } from '../lib/links';
import { useMotion, whenVisible } from '../lib/motion';
import { DESKTOP_PLATFORMS, PLATFORM_LABEL, type DesktopPlatform } from '../lib/os';
import {
    ALL_RELEASES_URL,
    assetsFor,
    NIGHTLY_RELEASES_URL,
    primaryAsset,
    type EditorAsset,
    type Nightly,
    type NightlyState,
} from '../lib/releases';
import { Words } from '../sections/Hero';

// README.md, "Getting started", and CONTRIBUTING.md.
const INSTALL: Record<DesktopPlatform, { steps: string[]; command?: string }> = {
    windows: {
        steps: [
            'Unzip the archive and run jasperengine-editor.exe.',
            'The build is not code-signed yet, so SmartScreen may ask you to confirm: More info, then Run anyway.',
        ],
    },
    macos: {
        steps: ['Open the .dmg and drag JasperEngine to Applications.', 'The .zip holds the same app.'],
    },
    linux: {
        steps: ['Make the .AppImage executable and run it, or unzip the .zip.'],
        command: 'chmod +x JasperEngine-*.AppImage',
    },
};

const REASON: Record<string, string> = {
    'rate-limited': 'GitHub limits how often a browser may ask for the release list, and this one has asked too often.',
    http: 'GitHub did not answer the request for the release list.',
    network: 'The release list could not be loaded.',
    'no-nightly': 'No nightly build was found in the newest releases.',
};

function CopyDigest({ digest }: { digest: string }) {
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
            aria-label={copied ? 'SHA-256 copied' : `Copy the SHA-256: ${digest}`}
            title={digest}
        >
            <code>SHA-256 {digest.slice(0, 12)}…</code>
            {copied ? <CheckIcon /> : <CopyIcon />}
        </button>
    );
}

function FileRow({ asset, primary }: { asset: EditorAsset; primary: boolean }) {
    return (
        <li className="file">
            <div className="file__info">
                <span className="file__format">
                    {FORMAT_LABEL[asset.format]}
                    {primary ? <span className="chip chip--small">Recommended</span> : null}
                </span>
                <span className="file__meta">
                    {[archLabel(asset.arch), formatBytes(asset.size)].filter(Boolean).join(' · ')}
                </span>
                {asset.sha256 ? <CopyDigest digest={asset.sha256} /> : null}
            </div>
            <a className={`btn ${primary ? 'btn--primary' : 'btn--glass'} btn--small`} href={asset.url} aria-label={`Download ${asset.name}`}>
                <DownloadIcon /> Download
            </a>
        </li>
    );
}

function PlatformCard({ platform, state, mine }: { platform: DesktopPlatform; state: NightlyState; mine: boolean }) {
    const assets = state.status === 'ok' ? assetsFor(state.nightly, platform) : [];
    const install = INSTALL[platform];
    return (
        <article className={`pcard glass${mine ? ' pcard--mine' : ''}`} id={platform} aria-labelledby={`${platform}-title`}>
            <header className="pcard__head">
                <PlatformIcon platform={platform} className="pcard__icon" />
                <h3 className="h3" id={`${platform}-title`}>
                    {PLATFORM_LABEL[platform]}
                </h3>
                {mine ? <span className="chip">Your system</span> : null}
            </header>
            {state.status === 'loading' ? (
                <ul className="files" aria-busy="true" aria-label="Loading the builds">
                    <li className="file file--skeleton" />
                    {platform !== 'windows' ? <li className="file file--skeleton" /> : null}
                </ul>
            ) : assets.length ? (
                <ul className="files">
                    {assets.map((a, i) => (
                        <FileRow asset={a} primary={i === 0} key={a.name} />
                    ))}
                </ul>
            ) : (
                <div className="files files--fallback">
                    <a className="btn btn--glass btn--small" href={state.status === 'ok' ? state.nightly.pageUrl : NIGHTLY_RELEASES_URL}>
                        <GitHubIcon /> Get it on GitHub
                    </a>
                </div>
            )}
            <div className="pcard__install">
                <h4>Install</h4>
                <ol>
                    {install.steps.map((s) => (
                        <li key={s}>{s}</li>
                    ))}
                </ol>
                {install.command ? (
                    <pre className="code pcard__cmd">
                        <code>{install.command}</code>
                    </pre>
                ) : null}
            </div>
        </article>
    );
}

function Recommended({ state, platform }: { state: NightlyState; platform: DesktopPlatform | null | undefined }) {
    const card = useRef<HTMLDivElement>(null);
    useEffect(() => {
        if (!card.current || !supportsRefraction()) return;
        return refract(card.current, { radius: 34, bezel: 22, strength: 44 });
    }, []);

    const nightly: Nightly | null = state.status === 'ok' ? state.nightly : null;
    const asset = nightly && platform ? primaryAsset(nightly, platform) : null;

    let body;
    if (platform === null) {
        body = (
            <div className="rec__main">
                <div className="rec__devices" aria-hidden="true">
                    <PhoneIcon />
                    <AndroidIcon />
                    <WebIcon />
                </div>
                <p className="rec__title">Pick your desktop below</p>
                <p className="body">
                    The editor runs on Windows, macOS and Linux. The games you make with it also run on Android, iOS
                    and the web.
                </p>
            </div>
        );
    } else {
        body = (
            <div className="rec__main">
                {platform ? <PlatformIcon platform={platform} className="rec__icon" /> : <DownloadIcon className="rec__icon" />}
                <p className="rec__title">{platform ? `JasperEngine for ${PLATFORM_LABEL[platform]}` : 'JasperEngine'}</p>
                <p className="rec__file">
                    {asset
                        ? `${asset.name} · ${formatBytes(asset.size)}`
                        : state.status === 'loading'
                          ? 'Finding the newest nightly'
                          : 'Builds are on the GitHub releases page'}
                </p>
                <div className="rec__actions">
                    {state.status === 'unavailable' ? (
                        <a className="btn btn--primary btn--large" href={NIGHTLY_RELEASES_URL}>
                            <GitHubIcon /> Open the nightly builds
                        </a>
                    ) : (
                        <a className="btn btn--primary btn--large" href={asset ? asset.url : platform ? `#${platform}` : '#platforms'}>
                            <DownloadIcon /> {platform ? `Download for ${PLATFORM_LABEL[platform]}` : 'Choose a platform'}
                        </a>
                    )}
                </div>
            </div>
        );
    }

    return (
        <div className="rec glass" ref={card} data-intro>
            {body}
            <dl className="rec__facts">
                <div>
                    <dt>Build</dt>
                    <dd>{nightly ? <code>{nightly.tag}</code> : state.status === 'loading' ? <span className="skel" /> : 'Nightly'}</dd>
                </div>
                <div>
                    <dt>Built</dt>
                    <dd>{nightly ? formatDate(nightly.date) : state.status === 'loading' ? <span className="skel" /> : 'Every night'}</dd>
                </div>
                <div>
                    <dt>Checksums</dt>
                    <dd>
                        {nightly?.checksumsUrl ? (
                            <a className="inline-link" href={nightly.checksumsUrl}>
                                SHA256SUMS
                            </a>
                        ) : state.status === 'loading' ? (
                            <span className="skel" />
                        ) : (
                            'On each release'
                        )}
                    </dd>
                </div>
                <div>
                    <dt>Changes</dt>
                    <dd>
                        <a className="inline-link" href={nightly ? nightly.pageUrl : NIGHTLY_RELEASES_URL}>
                            Release notes
                        </a>
                    </dd>
                </div>
            </dl>
            {state.status === 'unavailable' ? (
                <p className="rec__error" role="status">
                    <span className="dot dot--warn" aria-hidden="true" /> {REASON[state.reason]} The downloads are on GitHub.
                </p>
            ) : null}
        </div>
    );
}

export function DownloadPage() {
    const state = useNightly();
    const platform = useDesktopPlatform();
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
                        <Words text="Download JasperEngine" />
                    </h1>
                    <p className="lead dlh__lead">
                        The editor for Windows, macOS and Linux, built every night from <code>main</code>.
                    </p>
                    <Recommended state={state} platform={platform} />
                    <div className="notice glass" data-intro role="note">
                        <span className="dot dot--warn" aria-hidden="true" />
                        <p>
                            <strong>Nightlies are pre-release builds.</strong> JasperEngine is in active development, and
                            these are previews of <code>main</code> rather than stable releases. Formats are versioned
                            and migrated, so projects keep opening as the engine moves.
                        </p>
                    </div>
                </section>

                <section className="wrap dl-section" id="platforms" aria-labelledby="platforms-title">
                    <div className="dl-section__head">
                        <h2 className="h2" id="platforms-title">
                            Every platform and format
                        </h2>
                        <a className="text-link" href={ALL_RELEASES_URL}>
                            All releases <ExternalIcon />
                        </a>
                    </div>
                    <div className="pcards">
                        {DESKTOP_PLATFORMS.map((p) => (
                            <PlatformCard key={p} platform={p} state={state} mine={platform === p} />
                        ))}
                    </div>
                </section>

                <section className="wrap dl-section" aria-labelledby="more-title">
                    <h2 className="sr-only" id="more-title">
                        Checksums, source and other platforms
                    </h2>
                    <div className="more" data-reveal-group>
                        <article className="more__card glass">
                            <h3 className="h3">Check a download</h3>
                            <p className="body">
                                Each build&rsquo;s SHA-256 is listed above and in the release&rsquo;s SHA256SUMS file.
                                Compare it with the file you downloaded:
                            </p>
                            <pre className="code more__code">
                                <code>
                                    <span className="tok-c"># Linux</span>
                                    {'\n'}sha256sum JasperEngine-*.AppImage{'\n'}
                                    <span className="tok-c"># macOS</span>
                                    {'\n'}shasum -a 256 JasperEngine-*.dmg{'\n'}
                                    <span className="tok-c"># Windows (PowerShell)</span>
                                    {'\n'}Get-FileHash JasperEngine-*.zip
                                </code>
                            </pre>
                        </article>
                        <article className="more__card glass">
                            <h3 className="h3">Build it from source</h3>
                            <p className="body">On Linux, Docker is all the build needs. Windows and macOS build with CMake.</p>
                            <pre className="code more__code">
                                <code>
                                    tools/build.sh linux{'\n'}build/linux/editor-install/bin/jasperengine-editor
                                </code>
                            </pre>
                            <a className="text-link" href={LINKS.gettingStarted}>
                                Read the build instructions <ArrowIcon />
                            </a>
                        </article>
                        <article className="more__card glass">
                            <h3 className="h3">Ship to phones and the web</h3>
                            <p className="body">
                                Android, iOS and web games are built from the desktop editor, in Build Settings. The
                                prebuilt players for each target come with every nightly.
                            </p>
                            <a className="text-link" href={LINKS.shipping}>
                                Read the shipping guide <ArrowIcon />
                            </a>
                        </article>
                    </div>
                </section>
            </main>
            <Footer />
        </>
    );
}
