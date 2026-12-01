// PROTOTYPE (throwaway) - Variant B, Lo-Fi anchor.
// Paper-yellow, Times + Helvetica + Courier colliding, rotated elements,
// halftone dots, Risograph misregistration. Differentiator: projects pinned
// as rotated index cards held on with tape.
import { Link } from "react-router-dom";
import { personalInfo, home, experience, projects, posts, formatDate, proof, proofSource, nav, stack } from "./content";

const tilt = [-3, 2.5, -1.5, 3.5, -2];

export default function VariantLoFi() {
  return (
    <div className="pb">
      <header className="pb-top">
        <Link to="/" className="pb-brand">S.P. Bandaru</Link>
        <nav className="pb-nav" aria-label="Primary navigation">
          {nav.map((l) => <a key={l.label} href={l.href}>{l.label}</a>)}
          <a href={`mailto:${personalInfo.email}`}>Email</a>
        </nav>
      </header>

      <section className="pb-hero">
        <div className="pb-dots" aria-hidden="true" />
        <h1 className="pb-name">{personalInfo.firstName}<br />{personalInfo.lastName}</h1>
        <p className="pb-role" style={{ transform: "rotate(-2deg)" }}>
          {personalInfo.title} at {personalInfo.company} · {personalInfo.team}
        </p>
        <p className="pb-tag">{home.heroTagline}</p>
      </section>

      <ul className="pb-proof">
        {proof.map((m, i) => (
          <li key={m.label} style={{ transform: `rotate(${tilt[i]}deg)` }}>
            <Link to={proofSource.href}>
              <b>{m.value}</b>
              <span>{m.label}</span>
              <small>{proofSource.company}: {m.how}</small>
            </Link>
          </li>
        ))}
      </ul>

      <section className="pb-section" id="work">
        <h2 className="pb-h2">Selected work</h2>
        <div className="pb-cards">
          {projects.map((p, i) => (
            <article key={p.slug} className="pb-card" style={{ transform: `rotate(${tilt[(i + 1) % tilt.length]}deg)` }}>
              <span className="pb-tape" aria-hidden="true" />
              <p className="pb-card-year">{p.year}</p>
              <h3><Link to={`/work/${p.slug}`}>{p.name}</Link></h3>
              <p className="pb-card-sub">{p.subtitle}</p>
              <p>{p.blurb}</p>
              <Link to={`/work/${p.slug}`} className="pb-card-link">Read the case study</Link>
            </article>
          ))}
        </div>
      </section>

      <section className="pb-section" id="experience">
        <h2 className="pb-h2">Experience</h2>
        <ol className="pb-log">
          {experience.map((e) => (
            <li key={e.company + e.period}>
              <p className="pb-log-when">{e.period}</p>
              <p className="pb-log-what"><b>{e.company}</b> · {e.role}{e.project ? ` · ${e.project}` : ""}</p>
              <p className="pb-log-note">{e.highlights[0]}</p>
            </li>
          ))}
        </ol>
      </section>

      <section className="pb-section pb-about" id="about">
        <h2 className="pb-h2">About</h2>
        <p>{home.about}</p>
        <p className="pb-stack">{stack.join(" + ")}</p>
      </section>

      {posts.length > 0 && (
        <section className="pb-section" id="writing">
          <h2 className="pb-h2">Writing</h2>
          <ul className="pb-posts">
            {posts.slice(0, 3).map((post, i) => (
              <li key={post.slug} style={{ transform: `rotate(${tilt[(i + 2) % tilt.length] / 2}deg)` }}>
                <Link to={`/writing/${post.slug}`}>{post.title}</Link>
                <small>{formatDate(post.date)}</small>
              </li>
            ))}
          </ul>
        </section>
      )}

      <footer className="pb-contact" id="contact">
        <h2 className="pb-h2">Write to me</h2>
        <a className="pb-email" href={`mailto:${personalInfo.email}`}>{personalInfo.email}</a>
        <p className="pb-links">
          <a href={personalInfo.github}>GitHub</a> / <a href={personalInfo.linkedin}>LinkedIn</a> / <Link to="/resume">Résumé</Link>
        </p>
      </footer>
    </div>
  );
}
