import { StrictMode } from 'react';
import { hydrateRoot } from 'react-dom/client';
import { HomePage } from '../pages/Home';
import '../styles/base.css';
import '../styles/home.css';

hydrateRoot(
    document.getElementById('root')!,
    <StrictMode>
        <HomePage />
    </StrictMode>,
);
