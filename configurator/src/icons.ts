// Button symbols, on a 24×24 grid. The same outlines go on the 3D preview and
// into the SVG sheet for printing.
export const ICONS: Record<string, { name: string; path: string }> = {
  up: { name: 'Su', path: 'M12 4 20 13H15V20H9V13H4Z' },
  down: { name: 'Giù', path: 'M12 20 4 11H9V4H15V11H20Z' },
  left: { name: 'Sinistra', path: 'M4 12 13 4V9H20V15H13V20Z' },
  right: { name: 'Destra', path: 'M20 12 11 20V15H4V9H11V4Z' },
  plus: { name: 'Più', path: 'M10 4H14V10H20V14H14V20H10V14H4V10H10Z' },
  minus: { name: 'Meno', path: 'M4 10H20V14H4Z' },
  lights: { name: 'Fari', path: 'M11 5C6 5 3 8 3 12S6 19 11 19ZM13 6H21V8H13ZM13 11H21V13H13ZM13 16H21V18H13Z' },
  wiper: { name: 'Tergicristallo', path: 'M2 11C8 4 16 4 22 11L19.5 13C15 8.5 9 8.5 4.500 13ZM11 14 17 6 18.500 7.200 13.500 15V20H10.500V15Z' },
  radio: { name: 'Radio', path: 'M9 3H15V13H9ZM5 10H7V15H17V10H19V17H13V20H16V22H8V20H11V17H5Z' },
  flag: { name: 'Bandiera', path: 'M5 3H7V21H5ZM8 4H12V8H8ZM12 8H16V12H12ZM16 4H20V8H16ZM8 12H12V14H8ZM16 12H20V14H16Z' },
  camera: { name: 'Vista', path: 'M2 12C5 7 8 5 12 5S19 7 22 12C19 17 16 19 12 19S5 17 2 12ZM12 8A4 4 0 1 0 12 16 4 4 0 1 0 12 8Z' },
  horn: { name: 'Clacson', path: 'M3 10H7L16 4V20L7 14H3ZM18 8C20.500 10 20.500 14 18 16Z' },
  power: { name: 'Avvio motore', path: 'M10.500 2H13.500V12H10.500ZM8 5V8.400A6.500 6.500 0 1 0 16 8.400V5A9.500 9.500 0 1 1 8 5Z' },
};
