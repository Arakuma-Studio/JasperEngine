import { siAndroid, siApple, siClaude, siCplusplus, siCursor, siGithub, siLinux, siLua } from 'simple-icons';
import type { DesktopPlatform } from '../lib/os';

type IconProps = { className?: string; title?: string };

function Brand({ path, className, title }: IconProps & { path: string }) {
    return (
        <svg viewBox="0 0 24 24" className={className} fill="currentColor" aria-hidden={title ? undefined : true} role={title ? 'img' : undefined}>
            {title ? <title>{title}</title> : null}
            <path d={path} />
        </svg>
    );
}

export const AppleIcon = (p: IconProps) => <Brand path={siApple.path} {...p} />;
export const LinuxIcon = (p: IconProps) => <Brand path={siLinux.path} {...p} />;
export const AndroidIcon = (p: IconProps) => <Brand path={siAndroid.path} {...p} />;
export const GitHubIcon = (p: IconProps) => <Brand path={siGithub.path} {...p} />;
export const LuaIcon = (p: IconProps) => <Brand path={siLua.path} {...p} />;
export const CppIcon = (p: IconProps) => <Brand path={siCplusplus.path} {...p} />;
export const ClaudeIcon = (p: IconProps) => <Brand path={siClaude.path} {...p} />;
export const CursorIcon = (p: IconProps) => <Brand path={siCursor.path} {...p} />;

// Simple Icons does not carry the Windows mark; this is the plain four-pane window.
export function WindowsIcon({ className, title }: IconProps) {
    return (
        <svg viewBox="0 0 24 24" className={className} fill="currentColor" aria-hidden={title ? undefined : true} role={title ? 'img' : undefined}>
            {title ? <title>{title}</title> : null}
            <path d="M1.5 3.6 10.2 2.4v8.4H1.5zM11.3 2.25 22.5.75v10.05H11.3zM1.5 11.9h8.7v8.45L1.5 19.15zM11.3 11.9h11.2v10.9l-11.2-1.5z" />
        </svg>
    );
}

export function PhoneIcon({ className }: IconProps) {
    return (
        <svg viewBox="0 0 24 24" className={className} fill="none" stroke="currentColor" strokeWidth="1.6" aria-hidden="true">
            <rect x="6" y="2.5" width="12" height="19" rx="3" />
            <path d="M10.5 18.5h3" strokeLinecap="round" />
        </svg>
    );
}

export function WebIcon({ className }: IconProps) {
    return (
        <svg viewBox="0 0 24 24" className={className} fill="none" stroke="currentColor" strokeWidth="1.6" aria-hidden="true">
            <circle cx="12" cy="12" r="9.25" />
            <path d="M2.75 12h18.5M12 2.75c2.6 2.6 3.9 5.7 3.9 9.25S14.6 18.65 12 21.25C9.4 18.65 8.1 15.55 8.1 12S9.4 5.35 12 2.75Z" />
        </svg>
    );
}

export function ArrowIcon({ className }: IconProps) {
    return (
        <svg viewBox="0 0 24 24" className={className} fill="none" stroke="currentColor" strokeWidth="1.8" aria-hidden="true">
            <path d="M5 12h13M13 6l6 6-6 6" strokeLinecap="round" strokeLinejoin="round" />
        </svg>
    );
}

export function ExternalIcon({ className }: IconProps) {
    return (
        <svg viewBox="0 0 24 24" className={className} fill="none" stroke="currentColor" strokeWidth="1.8" aria-hidden="true">
            <path d="M14 4h6v6M20 4l-9 9M18 14v5a1 1 0 0 1-1 1H5a1 1 0 0 1-1-1V7a1 1 0 0 1 1-1h5" strokeLinecap="round" strokeLinejoin="round" />
        </svg>
    );
}

export function DownloadIcon({ className }: IconProps) {
    return (
        <svg viewBox="0 0 24 24" className={className} fill="none" stroke="currentColor" strokeWidth="2" aria-hidden="true">
            <path d="M12 3.5v12M6.5 10.5 12 16l5.5-5.5M4.5 20.5h15" strokeLinecap="round" strokeLinejoin="round" />
        </svg>
    );
}

export function ChevronIcon({ className }: IconProps) {
    return (
        <svg viewBox="0 0 24 24" className={className} fill="none" stroke="currentColor" strokeWidth="2" aria-hidden="true">
            <path d="m6 9 6 6 6-6" strokeLinecap="round" strokeLinejoin="round" />
        </svg>
    );
}

export function CheckIcon({ className }: IconProps) {
    return (
        <svg viewBox="0 0 24 24" className={className} fill="none" stroke="currentColor" strokeWidth="2.4" aria-hidden="true">
            <path d="m5 12.5 4.5 4.5L19 7.5" strokeLinecap="round" strokeLinejoin="round" />
        </svg>
    );
}

export function CopyIcon({ className }: IconProps) {
    return (
        <svg viewBox="0 0 24 24" className={className} fill="none" stroke="currentColor" strokeWidth="1.8" aria-hidden="true">
            <rect x="8.5" y="8.5" width="12" height="12" rx="2.5" />
            <path d="M15.5 8.5V5.5a2 2 0 0 0-2-2h-8a2 2 0 0 0-2 2v8a2 2 0 0 0 2 2h3" />
        </svg>
    );
}

export function PlatformIcon({ platform, className }: { platform: DesktopPlatform; className?: string }) {
    if (platform === 'windows') return <WindowsIcon className={className} />;
    if (platform === 'macos') return <AppleIcon className={className} />;
    return <LinuxIcon className={className} />;
}

export function HeartIcon({ className }: IconProps) {
    return (
        <svg viewBox="0 0 24 24" className={className} fill="currentColor" aria-hidden="true">
            <path d="M12 20.6c-.3 0-.6-.1-.8-.3C5.5 15.5 2.5 12.7 2.5 8.9 2.5 6 4.7 3.8 7.5 3.8c1.8 0 3.4.9 4.5 2.4 1.1-1.5 2.7-2.4 4.5-2.4 2.8 0 5 2.2 5 5.1 0 3.8-3 6.6-8.7 11.4-.2.2-.5.3-.8.3Z" />
        </svg>
    );
}
