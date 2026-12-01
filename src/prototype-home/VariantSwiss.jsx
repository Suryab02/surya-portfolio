// PROTOTYPE (throwaway) - Variant A, Swiss anchor.
// White, Helvetica Neue, Swiss Red, hairline grid, left-aligned. Differentiator:
// section numbers set as giant condensed red numerals in the left margin, with
// work and experience laid out as hairline-ruled timetable rows.
import { Link } from "react-router-dom";
import { personalInfo, home, experience, projects, posts, formatDate, proof, proofSource, nav, stack } from "./content";

function Section({ n, id, title, children }) {
  return (
    <section className="pa-section" id={id}>
      <div className="pa-folio" aria-hidden="true">{n}</div>
      <div className="pa-body">
        <h2 className="pa-h2">{title}</h2>
        {children}
      </div>
    </section>
  );
}

export default function VariantSwiss() {
  return (
    <div className="pa">
      <header className="pa-top">
        <Link to="/" className="pa-brand">{personalInfo.name}</Link>
        <nav className="pa-nav" aria-label="Primary navigation">
          {nav.map((l) => <a key={l.label} href={l.href}>{l.label}</a>)}
          <a href={`mailto:${personalInfo.email}`}>Email</a>
        </nav>
      </header>

      <section className="pa-hero">
        <h1 className="pa-name">{personalInfo.firstName}<br />{personalInfo.lastName}</h1>
        <div className="pa-hero-meta">
          <p className="pa-role">{personalInfo.title}, {personalInfo.company}<br />{personalInfo.team}</p>
          <p className="pa-tag">{home.heroTagline}</p>
          <p className="pa-loc">{personalInfo.availability}</p>
        </div>
      </section>

      <div className="pa-metrics">
        {proof.map((m) => (
          <Link key={m.label} to={proofSource.href} className="pa-metric">
            <span className="pa-metric-num">{m.value}</span>
            <span className="pa-metric-label">{m.label}</span>
            <span className="pa-metric-src">{proofSource.company} · {m.how}</span>
          </Link>
        ))}
      </div>

      <Section n="01" id="work" title="Selected work">
        <ol className="pa-rows">
          {projects.map((p) => (
            <li key={p.slug} className="pa-row">
              <span className="pa-cell-year">{p.year}</span>
              <span className="pa-cell-main"><Link to={`/work/${p.slug}`}>{p.name}</Link><small>{p.subtitle}</small></span>
              <span className="pa-cell-text">{p.blurb}</span>
              <Link className="pa-cell-link" to={`/work/${p.slug}`}>Case study</Link>
            </li>
          ))}
        </ol>
      </Section>

      <Section n="02" id="experience" title="Experience">
        <ol className="pa-rows">
          {experience.map((e) => (
            <li key={e.company + e.period} className="pa-row">
              <span className="pa-cell-year">{e.period}</span>
              <span className="pa-cell-main">{e.company}<small>{e.role}{e.project ? ` · ${e.project}` : ""}</small></span>
              <span className="pa-cell-text">{e.highlights[0]}</span>
              <Link className="pa-cell-link" to={`/resume#${e.company.toLowerCase().replace(/\s+/g, "-")}`}>Résumé</Link>
            </li>
          ))}
        </ol>
      </Section>

      <Section n="03" id="about" title="About">
        <p className="pa-about">{home.about}</p>
        <p className="pa-stack">{stack.join(" / ")}</p>
      </Section>

      {posts.length > 0 && (
        <Section n="04" id="writing" title="Writing">
          <ol className="pa-rows">
            {posts.slice(0, 3).map((post) => (
              <li key={post.slug} className="pa-row pa-row-short">
                <span className="pa-cell-year">{formatDate(post.date)}</span>
                <span className="pa-cell-main"><Link to={`/writing/${post.slug}`}>{post.title}</Link></span>
              </li>
            ))}
          </ol>
        </Section>
      )}

      <Section n="05" id="contact" title="Contact">
        <a className="pa-email" href={`mailto:${personalInfo.email}`}>{personalInfo.email}</a>
        <p className="pa-links">
          <a href={personalInfo.github}>GitHub</a>
          <a href={personalInfo.linkedin}>LinkedIn</a>
          <Link to="/resume">Résumé</Link>
        </p>
      </Section>
    </div>
  );
}
