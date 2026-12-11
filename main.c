#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#define MAX_LINE 255
#define MAX_VALUE 2147483647L
#define MAX_EVENTS 1000
#define DAY_MINUTES 1440
#define ARCHIVE_MINUTES 60
#define ARCHIVE_COUNT 30
#define SPACE " \t\r\v\f"

typedef struct
{
    int h;
    int m;
    int node;
    int messages;
    int errors;
} Event;

enum
{
    READ_ERROR = -1,
    END_OF_FILE,
    LINE_OK,
    LINE_TOO_LONG,
    LINE_INVALID
};

enum
{
    ARCHIVE_SAME_FILE = -1,
    ARCHIVE_ERROR,
    ARCHIVE_WRITTEN
};

static int archive_events(const char *input, const char *archive);
static int search_archive(const char *path, int node);
static int sort_archive(const char *path);
static void sort_events(Event *events, size_t count);
static int read_event(FILE *file, Event *event, unsigned long *line_number);
static int read_line(FILE *file, char *line);
static int read_number(const char **text, int *number);
static const char *parse_event(const char *line, Event *event);
static int add_event(Event *buffer, int *count, const Event *event);
static int minutes_between(const Event *first, const Event *next);
static int should_archive(int count, long minutes);
static int remove_duplicates(Event *buffer, int count);
static int print_event(FILE *file, const Event *event);
static int write_archive(FILE *input, const char *path, const Event *buffer, int count);
static int compare_files(FILE *input, FILE *archive);

int main(int argc, char *argv[])
{
    if (argc == 4 && strcmp(argv[1], "--archive") == 0)
    {
        return archive_events(argv[2], argv[3]);
    }
    if (argc == 4 && strcmp(argv[1], "--search") == 0)
    {
        const char *text = argv[3];
        int node;

        if (!read_number(&text, &node) || *text != '\0')
        {
            fputs("Неверный номер узла. Укажите целое число от 0 до 2147483647.\n", stderr);
            return EXIT_FAILURE;
        }
        return search_archive(argv[2], node);
    }
    if (argc == 3 && strcmp(argv[1], "--sort") == 0)
    {
        return sort_archive(argv[2]);
    }
    if (argc == 3 && strncmp(argv[1], "--", 2) != 0)
    {
        return archive_events(argv[1], argv[2]);
    }

    fputs("Укажите режим и аргументы:\n"
          "  --archive <файл событий> <архив>\n"
          "  --search <архив> <номер узла>\n"
          "  --sort <архив>\n", stderr);
    return EXIT_FAILURE;
}

static int archive_events(const char *input, const char *archive)
{
    FILE *file;
    Event buffer[MAX_EVENTS];
    Event event;
    int count = 0;
    unsigned long received = 0;
    unsigned long bad = 0;
    unsigned long written = 0;
    unsigned long removed = 0;
    long minutes = 0;
    unsigned long line_number = 0;
    unsigned long archive_line = 0;
    int status;

    if (strcmp(input, archive) == 0)
    {
        fputs("Файл событий и архив должны быть разными.\n", stderr);
        return EXIT_FAILURE;
    }

    file = fopen(input, "rb");
    if (file == NULL)
    {
        fprintf(stderr, "Не удалось открыть файл: %s\n", input);
        return EXIT_FAILURE;
    }

    while ((status = read_event(file, &event, &line_number)) > END_OF_FILE)
    {
        received++;
        if (status == LINE_INVALID)
        {
            bad++;
            continue;
        }
        if (!add_event(buffer, &count, &event))
        {
            fprintf(stderr, "Строка %lu: буфер заполнен. Незаписанных событий: %d.\n",
                    line_number, count);
            fclose(file);
            return EXIT_FAILURE;
        }
        if (count > 1)
        {
            minutes += minutes_between(&buffer[count - 2], &buffer[count - 1]);
        }
        if (should_archive(count, minutes))
        {
            int unique = remove_duplicates(buffer, count);
            int result = write_archive(file, archive, buffer, unique);

            if (result != ARCHIVE_WRITTEN)
            {
                if (result == ARCHIVE_SAME_FILE)
                {
                    fputs("Файл событий и архив должны быть разными.\n", stderr);
                }
                else
                {
                    fprintf(stderr, "Не удалось записать архив: %s\n", archive);
                }
                fclose(file);
                return EXIT_FAILURE;
            }

            removed += count - unique;
            written += unique;
            archive_line = line_number;
            count = 0;
            minutes = 0;
        }
    }

    if (status == READ_ERROR)
    {
        fclose(file);
        fputs("Ошибка чтения файла.\n", stderr);
        return EXIT_FAILURE;
    }

    if (fclose(file) == EOF)
    {
        fputs("Ошибка закрытия файла событий.\n", stderr);
        return EXIT_FAILURE;
    }

    for (int i = 0; i < count; i++)
    {
        if (print_event(stdout, &buffer[i]) == EOF)
        {
            fputs("Ошибка вывода.\n", stderr);
            return EXIT_FAILURE;
        }
    }

    if (printf("Прошло минут в текущей порции: %ld\n", minutes) < 0)
    {
        fputs("Ошибка вывода.\n", stderr);
        return EXIT_FAILURE;
    }

    if (archive_line != 0)
    {
        status = printf("Последняя порция записана на строке %lu.\n", archive_line);
    }
    else
    {
        status = puts("Условие архивации не выполнено.");
    }

    if (status < 0 ||
        printf("Получено сообщений: %lu\n"
               "Ошибочных сообщений: %lu\n"
               "Корректных событий: %lu\n"
               "Удалено дубликатов: %lu\n"
               "Записано в архив: %lu\n"
               "Осталось в буфере: %d\n",
               received, bad, received - bad, removed, written, count) < 0 ||
        fflush(stdout) == EOF)
    {
        fputs("Ошибка вывода.\n", stderr);
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}

static int search_archive(const char *path, int node)
{
    FILE *file = fopen(path, "rb");
    Event event;
    unsigned long line_number = 0;
    unsigned long count = 0;
    int status;

    if (file == NULL)
    {
        fprintf(stderr, "Не удалось открыть архив: %s\n", path);
        return EXIT_FAILURE;
    }

    while ((status = read_event(file, &event, &line_number)) > END_OF_FILE)
    {
        if (status == LINE_OK && event.node == node)
        {
            if (print_event(stdout, &event) == EOF)
            {
                fclose(file);
                fputs("Ошибка вывода.\n", stderr);
                return EXIT_FAILURE;
            }
            count++;
        }
    }

    if (fclose(file) == EOF || status == READ_ERROR)
    {
        fprintf(stderr, "Ошибка чтения архива: %s\n", path);
        return EXIT_FAILURE;
    }
    if (printf("Найдено записей: %lu\n", count) < 0 || fflush(stdout) == EOF)
    {
        fputs("Ошибка вывода.\n", stderr);
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

static int sort_archive(const char *path)
{
    FILE *file = fopen(path, "rb");
    Event *events = NULL;
    Event event;
    size_t count = 0;
    size_t capacity = 0;
    unsigned long line_number = 0;
    int status;

    if (file == NULL)
    {
        fprintf(stderr, "Не удалось открыть архив: %s\n", path);
        return EXIT_FAILURE;
    }

    while ((status = read_event(file, &event, &line_number)) > END_OF_FILE)
    {
        if (status != LINE_OK)
        {
            continue;
        }
        if (count == capacity)
        {
            Event *more = NULL;

            if (capacity <= SIZE_MAX / sizeof *events / 2)
            {
                capacity = capacity == 0 ? 32 : capacity * 2;
                more = realloc(events, capacity * sizeof *events);
            }
            if (more == NULL)
            {
                free(events);
                fclose(file);
                fputs("Не хватает памяти для сортировки архива.\n", stderr);
                return EXIT_FAILURE;
            }
            events = more;
        }

        events[count++] = event;
    }

    if (fclose(file) == EOF || status == READ_ERROR)
    {
        free(events);
        fprintf(stderr, "Ошибка чтения архива: %s\n", path);
        return EXIT_FAILURE;
    }

    sort_events(events, count);
    for (size_t i = 0; i < count; i++)
    {
        if (print_event(stdout, &events[i]) == EOF)
        {
            free(events);
            fputs("Ошибка вывода.\n", stderr);
            return EXIT_FAILURE;
        }
    }
    free(events);

    if (fflush(stdout) == EOF)
    {
        fputs("Ошибка вывода.\n", stderr);
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

static void sort_events(Event *events, size_t count)
{
    for (size_t i = 1; i < count; i++)
    {
        Event event = events[i];
        size_t j = i;

        while (j > 0 && events[j - 1].errors < event.errors)
        {
            events[j] = events[j - 1];
            j--;
        }
        events[j] = event;
    }
}

static int read_event(FILE *file, Event *event, unsigned long *line_number)
{
    char line[MAX_LINE + 2];
    int status;
    const char *error;

    do
    {
        status = read_line(file, line);
        if (status <= END_OF_FILE)
        {
            return status;
        }
        (*line_number)++;
    }
    while (status == LINE_OK && line[0] == '\0');

    if (status == LINE_TOO_LONG)
    {
        error = "строка длиннее 255 символов";
    }
    else if (status == LINE_INVALID)
    {
        error = "недопустимый символ";
    }
    else
    {
        error = parse_event(line, event);
    }

    if (error != NULL)
    {
        fprintf(stderr, "Строка %lu: %s.\n", *line_number, error);
        return LINE_INVALID;
    }
    return LINE_OK;
}

static int read_line(FILE *file, char *line)
{
    int count = 0;
    int invalid = 0;
    int has_data = 0;
    int ch;

    while ((ch = fgetc(file)) != EOF && ch != '\n')
    {
        if (count < MAX_LINE + 1)
        {
            line[count++] = (char)ch;
        }
        else
        {
            count = MAX_LINE + 2;
        }

        if (ch == '\0')
        {
            invalid = 1;
            has_data = 1;
        }
        else if (strchr(SPACE, ch) == NULL)
        {
            has_data = 1;
        }
    }

    if (ch == EOF && ferror(file))
    {
        return READ_ERROR;
    }
    if (ch == EOF && count == 0)
    {
        return END_OF_FILE;
    }
    if (!has_data)
    {
        line[0] = '\0';
        return LINE_OK;
    }
    if (ch == '\n' && count > 0 && count <= MAX_LINE + 1 &&
        line[count - 1] == '\r')
    {
        count--;
    }
    if (count > MAX_LINE)
    {
        return LINE_TOO_LONG;
    }

    line[count] = '\0';
    return invalid ? LINE_INVALID : LINE_OK;
}

static int read_number(const char **text, int *number)
{
    char digits[MAX_LINE + 1];
    int length = 0;
    long value;

    if (**text < '0' || **text > '9' ||
        sscanf(*text, "%255[0-9]%n", digits, &length) != 1)
    {
        return 0;
    }

    errno = 0;
    value = strtol(digits, NULL, 10);
    if (errno == ERANGE || value > MAX_VALUE)
    {
        return 0;
    }

    *number = (int)value;
    *text += length;
    return 1;
}

static const char *parse_event(const char *line, Event *event)
{
    const char *text = line + strspn(line, SPACE);
    size_t spaces;

    if (!read_number(&text, &event->h) || event->h > 23 || *text != ':')
    {
        return "неверные часы или пропущено двоеточие";
    }
    text++;
    if (!read_number(&text, &event->m) || event->m > 59)
    {
        return "неверные минуты";
    }

    spaces = strspn(text, " \t");
    text += spaces;
    if (spaces == 0 || !read_number(&text, &event->node))
    {
        return "неверный номер узла";
    }
    spaces = strspn(text, " \t");
    text += spaces;
    if (spaces == 0 || !read_number(&text, &event->messages))
    {
        return "неверное количество сообщений";
    }
    spaces = strspn(text, " \t");
    text += spaces;
    if (spaces == 0 || !read_number(&text, &event->errors))
    {
        return "неверное количество ошибок";
    }
    if (text[strspn(text, SPACE)] != '\0')
    {
        return "лишние данные после последнего поля";
    }

    return NULL;
}

static int add_event(Event *buffer, int *count, const Event *event)
{
    if (*count >= MAX_EVENTS)
    {
        return 0;
    }

    buffer[*count] = *event;
    (*count)++;
    return 1;
}

static int minutes_between(const Event *first, const Event *next)
{
    int start = first->h * 60 + first->m;
    int end = next->h * 60 + next->m;

    if (end < start)
    {
        end += DAY_MINUTES;
    }

    return end - start;
}

static int should_archive(int count, long minutes)
{
    return count >= ARCHIVE_COUNT && minutes >= ARCHIVE_MINUTES;
}

static int remove_duplicates(Event *buffer, int count)
{
    int unique = 0;

    for (int i = 0; i < count; i++)
    {
        int j;

        for (j = 0; j < unique; j++)
        {
            if (buffer[i].node == buffer[j].node &&
                buffer[i].messages == buffer[j].messages &&
                buffer[i].errors == buffer[j].errors)
            {
                break;
            }
        }

        if (j == unique)
        {
            buffer[unique] = buffer[i];
            unique++;
        }
    }

    return unique;
}

static int print_event(FILE *file, const Event *event)
{
    int result = fprintf(file, "%02d:%02d %d %d %d\n", event->h, event->m,
                         event->node, event->messages, event->errors);
    return result < 0 ? EOF : 0;
}

static int write_archive(FILE *input, const char *path, const Event *buffer, int count)
{
    FILE *file = fopen(path, "a+b");
    int ok = 1;
    int comparison;
    long size;

    if (file == NULL)
    {
        return ARCHIVE_ERROR;
    }

    comparison = compare_files(input, file);
    if (comparison != 0)
    {
        fclose(file);
        return comparison > 0 ? ARCHIVE_SAME_FILE : ARCHIVE_ERROR;
    }

    if (fseek(file, 0, SEEK_END) != 0 || (size = ftell(file)) < 0)
    {
        ok = 0;
    }
    else if (size > 0)
    {
        int last;

        if (fseek(file, -1, SEEK_END) != 0 || (last = fgetc(file)) == EOF ||
            fseek(file, 0, SEEK_END) != 0 ||
            (last != '\n' && fputc('\n', file) == EOF))
        {
            ok = 0;
        }
    }

    for (int i = 0; ok && i < count; i++)
    {
        ok = print_event(file, &buffer[i]) != EOF;
    }

    if (fclose(file) == EOF)
    {
        return ARCHIVE_ERROR;
    }
    return ok ? ARCHIVE_WRITTEN : ARCHIVE_ERROR;
}

static int compare_files(FILE *input, FILE *archive)
{
#ifdef _WIN32
    BY_HANDLE_FILE_INFORMATION first, second;
    HANDLE input_handle = (HANDLE)_get_osfhandle(_fileno(input));
    HANDLE archive_handle = (HANDLE)_get_osfhandle(_fileno(archive));

    if (!GetFileInformationByHandle(input_handle, &first) ||
        !GetFileInformationByHandle(archive_handle, &second))
    {
        return -1;
    }
    return first.dwVolumeSerialNumber == second.dwVolumeSerialNumber &&
           first.nFileIndexHigh == second.nFileIndexHigh &&
           first.nFileIndexLow == second.nFileIndexLow;
#else
    struct stat first, second;

    if (fstat(fileno(input), &first) != 0 || fstat(fileno(archive), &second) != 0)
    {
        return -1;
    }
    return first.st_dev == second.st_dev && first.st_ino == second.st_ino;
#endif
}
