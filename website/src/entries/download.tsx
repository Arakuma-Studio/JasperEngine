import { StrictMode } from 'react';
import { hydrateRoot } from 'react-dom/client';
import { DownloadPage } from '../pages/Download';
import '../styles/base.css';
import '../styles/download.css';

hydrateRoot(
    document.getElementById('root')!,
    <StrictMode>
        <DownloadPage />
    </StrictMode>,
);
