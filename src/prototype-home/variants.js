// PROTOTYPE (throwaway): which homepage design variant to render.
import { useEffect, useState } from "react";
import { useLocation } from "react-router-dom";
import { SITE_URL } from "../components/PageMeta";
import VariantSwiss from "./VariantSwiss";
import VariantLoFi from "./VariantLoFi";
import VariantBrutalist from "./VariantBrutalist";

export const VARIANTS = [
  { key: "current", name: "Current design", Component: null },
  { key: "a", name: "Swiss timetable", Component: VariantSwiss },
  { key: "b", name: "Lo-Fi zine", Component: VariantLoFi },
  { key: "c", name: "Brutalist document", Component: VariantBrutalist },
];

// The switcher and variants never appear on the production domain, so a stray
// merge of this branch can't change the live homepage.
export function prototypeEnabled() {
  return typeof window !== "undefined" && window.location.hostname !== new URL(SITE_URL).hostname;
}

// Read ?variant= only after mount: the prerendered HTML is always the current
// design, so the first client render must match it.
export function usePrototypeVariant() {
  const { search } = useLocation();
  const [mounted, setMounted] = useState(false);
  useEffect(() => setMounted(true), []);
  const key = new URLSearchParams(search).get("variant");
  const variant = mounted && prototypeEnabled() ? VARIANTS.find((v) => v.key === key) || VARIANTS[0] : VARIANTS[0];
  useEffect(() => {
    if (variant.Component) document.documentElement.dataset.prototype = variant.key;
    else delete document.documentElement.dataset.prototype;
    return () => { delete document.documentElement.dataset.prototype; };
  }, [variant]);
  return { variant, mounted };
}
