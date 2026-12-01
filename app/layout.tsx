import type { Metadata } from "next";
import "./globals.css";

export const metadata: Metadata = {
  title: "OpenChat | Off-grid messaging",
  description: "A Bluetooth control portal for your OpenChat handheld.",
};

export default function RootLayout({ children }: Readonly<{ children: React.ReactNode }>) {
  return <html lang="en"><body>{children}</body></html>;
}
