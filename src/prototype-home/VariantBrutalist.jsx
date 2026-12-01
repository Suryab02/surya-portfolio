// PROTOTYPE (throwaway) - Variant C, Brutalist anchor.
// Pure white, black and blue; system fonts only (Times, Arial, Courier); hard
// offset shadows; native table and underlined blue links. Differentiator: the
// name set edge-to-edge in uppercase Times, filling the full viewport width.
import { Link } from "react-router-dom";
import { personalInfo, home, experience, projects, posts, formatDate, proof, proofSource, nav, skills } from "./content";

export default function VariantBrutalist() {
  return (
    <div className="pc">
      <nav className="pc-nav" aria-label="Primary navigation">
        {nav.map((l) => <a key={l.label} href={l.href}>{l.label}</a>)}
        <a href={`mailto:${personalInfo.email}`}>{personalInfo.email}</a>
      </nav>

      {/* SVG textLength stretches each line to exactly the full width, whatever
          the device's Times metrics, so the name always runs edge to edge. */}
      <h1 className="pc-name" aria-label={personalInfo.name}>
        {[[personalInfo.firstName, 140], [personalInfo.lastName, 230]].map(([line, h]) => (
          <svg key={line} viewBox={`0 0 1000 ${h * 0.7}`} aria-hidden="true" focusable="false">
            <text x="0" y={h * 0.67} textLength="1000" lengthAdjust="spacingAndGlyphs" fontSize={h}>{line.toUpperCase()}</text>
          </svg>
        ))}
      </h1>

      <div className="pc-intro">
        <p className="pc-role">{personalInfo.title} at {personalInfo.company}, {personalInfo.team}. {personalInfo.location}.</p>
        <p>{home.heroTagline}</p>
      </div>

      <div className="pc-proof">
        {proof.map((m) => (
          <Link key={m.label} to={proofSource.href} className="pc-block">
            <strong>{m.value}</strong>
            <span>{m.label}</span>
            <code>{proofSource.company}: {m.how}</code>
          </Link>
        ))}
      </div>

      <section className="pc-section" id="work">
        <h2>Work</h2>
        <table className="pc-table">
          <thead><tr><th>Year</th><th>Project</th><th>What it is</th><th>Links</th></tr></thead>
          <tbody>
            {projects.map((p) => (
              <tr key={p.slug}>
                <td>{p.year}</td>
                <td><Link to={`/work/${p.slug}`}>{p.name}</Link></td>
                <td>{p.blurb}</td>
                <td>
                  <Link to={`/work/${p.slug}`}>case study</Link>
                  {p.repo && <> · <a href={p.repo}>source</a></>}
                </td>
              </tr>
            ))}
          </tbody>
        </table>
      </section>

      <section className="pc-section" id="experience">
        <h2>Experience</h2>
        {experience.map((e) => (
          <div key={e.company + e.period} className="pc-block pc-job">
            <h3>{e.company} <code>{e.period}</code></h3>
            <p><b>{e.role}</b>{e.project ? `, ${e.project}` : ""}</p>
            <ul>{e.highlights.slice(0, 2).map((h) => <li key={h}>{h}</li>)}</ul>
          </div>
        ))}
      </section>

      <section className="pc-section" id="about">
        <h2>About</h2>
        <p className="pc-about">{home.about}</p>
        <dl className="pc-skills">
          {skills.slice(0, 6).map((s) => (
            <div key={s.category}><dt>{s.category}</dt><dd>{s.items.join(", ")}</dd></div>
          ))}
        </dl>
      </section>

      {posts.length > 0 && (
        <section className="pc-section" id="writing">
          <h2>Writing</h2>
          <ul className="pc-posts">
            {posts.slice(0, 3).map((post) => (
              <li key={post.slug}><Link to={`/writing/${post.slug}`}>{post.title}</Link> <code>{formatDate(post.date)}</code></li>
            ))}
          </ul>
        </section>
      )}

      <section className="pc-section pc-contact" id="contact">
        <h2>Contact</h2>
        <a href={`mailto:${personalInfo.email}`}>{personalInfo.email}</a>
        <p><a href={personalInfo.github}>GitHub</a> <a href={personalInfo.linkedin}>LinkedIn</a> <Link to="/resume">Résumé</Link></p>
      </section>
    </div>
  );
}
