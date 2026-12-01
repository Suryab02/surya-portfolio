// PROTOTYPE (throwaway): floating bar to flip between homepage design variants.
import { useEffect } from "react";
import { useNavigate } from "react-router-dom";
import { VARIANTS, prototypeEnabled } from "./variants";

const Arrow = ({ flip }) => (
  <svg width="16" height="16" viewBox="0 0 16 16" aria-hidden="true" style={flip ? { transform: "scaleX(-1)" } : undefined}>
    <path d="M10 3 5 8l5 5" fill="none" stroke="currentColor" strokeWidth="1.8" strokeLinecap="round" strokeLinejoin="round" />
  </svg>
);

export default function PrototypeSwitcher({ current, mounted }) {
  const navigate = useNavigate();
  const index = Math.max(0, VARIANTS.findIndex((v) => v.key === current.key));
  const go = (step) => {
    const next = VARIANTS[(index + step + VARIANTS.length) % VARIANTS.length];
    navigate(next.key === "current" ? "/" : `/?variant=${next.key}`, { replace: true });
    window.scrollTo({ top: 0, behavior: "instant" });
  };

  useEffect(() => {
    if (!mounted || !prototypeEnabled()) return undefined;
    const onKey = (e) => {
      if (e.target.closest?.("input, textarea, select, [contenteditable]")) return;
      if (e.key === "ArrowLeft") go(-1);
      if (e.key === "ArrowRight") go(1);
    };
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  });

  if (!mounted || !prototypeEnabled()) return null;
  return (
    <div className="proto-switcher" role="group" aria-label="Design prototype switcher">
      <button type="button" onClick={() => go(-1)} aria-label="Previous design"><Arrow /></button>
      <span className="proto-label">
        <b>{current.key === "current" ? "Now" : current.key.toUpperCase()}</b> {current.name}
        <small>{index + 1} of {VARIANTS.length}</small>
      </span>
      <button type="button" onClick={() => go(1)} aria-label="Next design"><Arrow flip /></button>
    </div>
  );
}
