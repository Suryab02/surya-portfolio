// PROTOTYPE (throwaway): shared content for the homepage design variants.
// Everything here is read from the real data files; nothing is invented.
import { personalInfo, home, experience, projects, skills } from "../data/data";
import { posts, formatDate } from "../lib/posts";

// Same figures as the live hero (src/components/sections/Hero.jsx), each one
// stated in full on the résumé's Infor entry.
export const proof = [
  { value: "10+", label: "production services", how: "C# / .NET microservices" },
  { value: "10k+", label: "records per pipeline run", how: "Excel/XML bulk ingestion" },
  { value: "40%", label: "faster reporting", how: "SQL & Oracle query tuning" },
  { value: "20+", label: "critical incidents resolved", how: "backend & login flows" },
];
export const proofSource = { company: "Infor", href: "/resume#infor" };

export const nav = [
  { label: "Work", href: "#work" },
  { label: "Experience", href: "#experience" },
  { label: "Writing", href: "/writing" },
  { label: "Résumé", href: "/resume" },
];

export const stack = ["C#", ".NET Core", "AWS", "SQL Server", "Angular"];

export { personalInfo, home, experience, projects, skills, posts, formatDate };
