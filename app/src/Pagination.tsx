import {useId, useState, type ReactNode} from 'react';

type PaginationProps<T> = {
  label: string;
  rows: readonly T[];
  pageSize?: number;
  children: (rows: readonly T[]) => ReactNode;
};

export function Pagination<T>({label, rows, pageSize = 10, children}: PaginationProps<T>) {
  const id = useId();
  const [page, setPage] = useState(0);
  const pageCount = Math.ceil(rows.length / pageSize);
  const currentPage = Math.min(page, Math.max(0, pageCount - 1));
  // Keep the correction if later updates make the old page available again.
  if (currentPage !== page) setPage(currentPage);
  const start = currentPage * pageSize;
  const end = Math.min(start + pageSize, rows.length);

  return <>
    <div id={id}>{children(rows.slice(start, end))}</div>
    {pageCount > 1 && <nav className="pagination" aria-label={`Paginación de ${label}`}>
      <button type="button" className="subtle" aria-label={`Página anterior de ${label}`}
        aria-controls={id} disabled={currentPage === 0} onClick={() => setPage(currentPage - 1)}>
        Anterior
      </button>
      <p role="status">Página {currentPage + 1} de {pageCount} · {start + 1}–{end} de {rows.length}</p>
      <button type="button" className="subtle" aria-label={`Página siguiente de ${label}`}
        aria-controls={id} disabled={currentPage === pageCount - 1} onClick={() => setPage(currentPage + 1)}>
        Siguiente
      </button>
    </nav>}
  </>;
}

type PaginatedTableProps<T> = Omit<PaginationProps<T>, 'children'> & {
  headers: readonly string[];
  children: (row: T) => ReactNode;
};

export function PaginatedTable<T>({headers, children, ...pagination}: PaginatedTableProps<T>) {
  return <Pagination {...pagination}>{rows =>
    <div className="table-scroll">
      <table aria-label={pagination.label}>
        <thead><tr>{headers.map(header => <th key={header} scope="col">{header}</th>)}</tr></thead>
        <tbody>{rows.map(children)}</tbody>
      </table>
    </div>
  }</Pagination>;
}
